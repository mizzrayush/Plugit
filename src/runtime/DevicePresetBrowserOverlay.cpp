#include "plugit/runtime/DevicePresetBrowserOverlay.h"
#include "plugit/runtime/UserPresetStore.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <set>
#include <sstream>

namespace plugit::runtime {
namespace {

class OverlayA11yHandler final : public juce::AccessibilityHandler {
public:
    explicit OverlayA11yHandler(DevicePresetBrowserOverlay& owner)
        : AccessibilityHandler(owner, juce::AccessibilityRole::dialogWindow)
        , owner_(owner)
    {}

    juce::String getTitle() const override { return "Device and Patch Preset Browser"; }
    juce::String getHelp() const override
    {
        return "Filter presets by tier, category, or search text. Use Up and Down arrows to select, "
               "Return to load, F to toggle Favorite, and Escape to close.";
    }

private:
    DevicePresetBrowserOverlay& owner_;
};

void configureFocusButton(juce::Button& b, const juce::String& title, const juce::String& desc)
{
    b.setWantsKeyboardFocus(true);
    b.setTitle(title);
    b.setDescription(desc);
}

} // namespace

DevicePresetBrowserOverlay::DevicePresetBrowserOverlay(
    PlugitAudioProcessor& processor,
    std::filesystem::path libraryRoot)
    : processor_(processor)
    , libraryRoot_(std::move(libraryRoot))
{
    setWantsKeyboardFocus(true);
    setTitle("Device Preset Browser");
    setDescription("Browse, search, favorite, save, duplicate, rename, delete, import and export presets.");

    titleLabel_.setText("DEVICE & PATCH PRESET BROWSER", juce::dontSendNotification);
    titleLabel_.setFont(juce::Font(juce::FontOptions(14.0f, juce::Font::bold)));
    titleLabel_.setColour(juce::Label::textColourId, juce::Colour(0xffe2e8f0u));
    addAndMakeVisible(titleLabel_);

    auto setupTab = [&](juce::TextButton& btn, FilterTab tab, const juce::String& desc) {
        btn.setClickingTogglesState(true);
        btn.setRadioGroupId(6401, juce::dontSendNotification);
        btn.onClick = [this, tab]() { setFilterTab(tab); };
        configureFocusButton(btn, btn.getButtonText() + " Filter", desc);
        addAndMakeVisible(btn);
    };
    tabAllBtn_.setToggleState(true, juce::dontSendNotification);
    setupTab(tabAllBtn_, FilterTab::All, "Show all factory patches and saved device presets");
    setupTab(tabFactoryBtn_, FilterTab::Factory, "Show curated factory patches only");
    setupTab(tabUserBtn_, FilterTab::User, "Show user saved device presets (.plugdevpreset)");
    setupTab(tabFavsBtn_, FilterTab::Favorites, "Show starred favorite presets");

    configureFocusButton(closeBtn_, "Close Browser", "Close the device preset browser overlay (Escape)");
    closeBtn_.onClick = [this]() {
        if (onRequestClose) onRequestClose();
        else setVisible(false);
    };
    addAndMakeVisible(closeBtn_);

    searchBox_.setTextToShowWhenEmpty("Search name, category, author, or tags...", juce::Colour(0xff64748bu));
    searchBox_.setTitle("Search Presets");
    searchBox_.setDescription("Filter visible presets by name, category, author, or tags");
    searchBox_.setWantsKeyboardFocus(true);
    searchBox_.onTextChange = [this]() { setSearchQuery(searchBox_.getText()); };
    addAndMakeVisible(searchBox_);

    categoryBox_.setTitle("Category Filter");
    categoryBox_.setDescription("Filter presets by sound category");
    categoryBox_.setWantsKeyboardFocus(true);
    categoryBox_.onChange = [this]() { setCategoryFilter(categoryBox_.getText()); };
    addAndMakeVisible(categoryBox_);

    listBox_.setRowHeight(28);
    listBox_.setColour(juce::ListBox::backgroundColourId, juce::Colour(0xff0b1220u));
    listBox_.setColour(juce::ListBox::outlineColourId, juce::Colour(0xff1e293bu));
    listBox_.setOutlineThickness(1);
    listBox_.setTitle("Preset Results List");
    listBox_.setDescription("Use arrow keys to navigate presets and Return to load");
    addAndMakeVisible(listBox_);

    detailTitleLabel_.setFont(juce::Font(juce::FontOptions(13.5f, juce::Font::bold)));
    detailTitleLabel_.setColour(juce::Label::textColourId, juce::Colour(0xfff1f5f9u));
    addAndMakeVisible(detailTitleLabel_);

    detailMetaLabel_.setFont(juce::Font(juce::FontOptions(11.5f)));
    detailMetaLabel_.setColour(juce::Label::textColourId, juce::Colour(0xff94a3b8u));
    detailMetaLabel_.setJustificationType(juce::Justification::topLeft);
    addAndMakeVisible(detailMetaLabel_);

    detailStatsLabel_.setFont(juce::Font(juce::FontOptions(11.0f)));
    detailStatsLabel_.setColour(juce::Label::textColourId, juce::Colour(0xff38bdf8u));
    detailStatsLabel_.setJustificationType(juce::Justification::topLeft);
    addAndMakeVisible(detailStatsLabel_);

    configureFocusButton(favBtn_, "Toggle Favorite", "Star or unstar the selected preset");
    favBtn_.onClick = [this]() { toggleFavoriteSelected(); };
    addAndMakeVisible(favBtn_);

    configureFocusButton(loadBtn_, "Load Selected Preset", "Apply the selected device preset or factory patch");
    loadBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff0284c7u));
    loadBtn_.onClick = [this]() { loadSelected(); };
    addAndMakeVisible(loadBtn_);

    configureFocusButton(saveAsBtn_,
        processor_.runtimeConfig().useStudio128Slots ? "Save As Device Preset" : "Save As User Preset",
        processor_.runtimeConfig().useStudio128Slots
            ? "Save current Perform panel controls as a .plugdevpreset file"
            : "Save current controls as a user .plugpreset file");
    saveAsBtn_.onClick = [this]() { promptSaveAsDialog(); };
    addAndMakeVisible(saveAsBtn_);

    configureFocusButton(dupBtn_, "Duplicate Preset", "Clone the selected user preset");
    dupBtn_.onClick = [this]() {
        if (const auto* sel = selectedEntry())
            duplicateSelected(sel->name + " Copy");
    };
    addAndMakeVisible(dupBtn_);

    configureFocusButton(renameBtn_, "Rename Preset", "Rename the selected user preset");
    renameBtn_.onClick = [this]() { promptRenameDialog(); };
    addAndMakeVisible(renameBtn_);

    configureFocusButton(delBtn_, "Delete Preset", "Delete the selected user preset from disk");
    delBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff7f1d1du));
    delBtn_.onClick = [this]() { deleteSelected(); };
    addAndMakeVisible(delBtn_);

    configureFocusButton(revealBtn_, "Reveal Presets Folder", "Open user presets folder in Windows Explorer");
    revealBtn_.onClick = [this]() { revealUserPresetFolder(); };
    addAndMakeVisible(revealBtn_);

    configureFocusButton(importBtn_, "Import Preset", "Import a .plugpreset or .plugdevpreset file into the browser");
    importBtn_.onClick = [this]() { triggerImportDialog(); };
    addAndMakeVisible(importBtn_);

    configureFocusButton(exportBtn_, "Export Preset", "Export the selected user preset to another location");
    exportBtn_.onClick = [this]() { triggerExportDialog(); };
    addAndMakeVisible(exportBtn_);

    refreshCatalog();
}

DevicePresetBrowserOverlay::~DevicePresetBrowserOverlay() = default;

void DevicePresetBrowserOverlay::setLibraryRoot(std::filesystem::path root)
{
    libraryRoot_ = std::move(root);
    refreshCatalog();
}

void DevicePresetBrowserOverlay::loadFavoritesFromDisk()
{
    favoriteKeys_.clear();
    const auto favPath = libraryRoot_ / "Library" / "DevicePresets" / "_favorites.json";
    std::ifstream ifs(favPath, std::ios::binary);
    if (!ifs) return;
    try {
        std::ostringstream ss;
        ss << ifs.rdbuf();
        const auto j = nlohmann::json::parse(ss.str());
        if (j.is_array()) {
            for (const auto& item : j) {
                if (item.is_string())
                    favoriteKeys_.insert(item.get<std::string>());
            }
        }
    } catch (...) {}
}

void DevicePresetBrowserOverlay::saveFavoritesToDisk() const
{
    const auto favDir = libraryRoot_ / "Library" / "DevicePresets";
    std::error_code ec;
    std::filesystem::create_directories(favDir, ec);
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& k : favoriteKeys_)
        arr.push_back(k);
    std::ofstream ofs(favDir / "_favorites.json", std::ios::binary | std::ios::trunc);
    if (ofs) ofs << arr.dump(2);
}

void DevicePresetBrowserOverlay::refreshCatalog()
{
    loadFavoritesFromDisk();
    allEntries_.clear();

    std::string devId;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& doc = processor_.patchDocument();
        devId = doc.scene().deviceId.empty() ? doc.name() : doc.scene().deviceId;
    }

    // Phase 7 (7.38 / 7.43): an exported plugin lists its compiled bank first.
    const auto compiledPresets = processor_.runtimeFactoryPresets();
    if (!compiledPresets.empty()) {
        for (const auto& fp : compiledPresets) {
            CatalogEntry e;
            e.isFactoryPatch = true;
            e.idOrPath = fp.id;
            e.name = fp.name;
            e.category = fp.category.empty() ? "Factory" : fp.category;
            e.author = fp.author.empty() ? "Plugit Factory" : fp.author;
            e.deviceId = devId;
            e.favoriteKey = "fac:" + fp.id;
            e.isFavorite = favoriteKeys_.count(e.favoriteKey) > 0;
            e.tagsSummary = "Compiled Factory Preset";
            allEntries_.push_back(std::move(e));
        }
    } else {
        for (const auto& fp : model::PatchDocument::factoryPresets()) {
            CatalogEntry e;
            e.isFactoryPatch = true;
            e.idOrPath = fp.id;
            e.name = fp.name;
            e.category = fp.category.empty() ? "Factory" : fp.category;
            e.author = "Plugit Factory";
            e.deviceId = devId;
            e.favoriteKey = "fac:" + fp.id;
            e.isFavorite = favoriteKeys_.count(e.favoriteKey) > 0;
            e.tagsSummary = "Curated Factory Patch";
            allEntries_.push_back(std::move(e));
        }
    }

    // Section I (7.145-7.147): per-vendor user presets (.plugpreset)
    const UserPresetStore userStore(processor_.resolvedUserPresetDir());
    for (const auto& up : userStore.list()) {
        CatalogEntry e;
        e.isFactoryPatch = false;
        e.isUserPreset = true;
        e.idOrPath = up.filePath.string();
        e.name = up.name;
        e.category = up.category.empty() ? "User" : up.category;
        e.author = up.author.empty() ? "User" : up.author;
        e.deviceId = devId;
        e.paramCount = up.params.size();
        e.favoriteKey = "usr:" + up.name;
        e.isFavorite = up.favorite || favoriteKeys_.count(e.favoriteKey) > 0;
        e.tagsSummary = up.tags.empty() ? "User Preset (.plugpreset)" : ("User Preset " + up.tags);
        allEntries_.push_back(std::move(e));
    }

    const auto diskPaths = model::ModulePackager::scanDevicePresets(libraryRoot_, devId);
    for (const auto& p : diskPaths) {
        model::DevicePresetArchive arc;
        if (model::ModulePackager::loadDevicePreset(p, arc)) {
            CatalogEntry e;
            e.isFactoryPatch = false;
            e.idOrPath = p.string();
            e.name = arc.presetName;
            e.category = arc.category.empty() ? "Custom" : arc.category;
            e.author = arc.author.empty() ? "Plugit User" : arc.author;
            e.deviceId = arc.deviceId;
            e.paramCount = arc.controlValues.size();
            e.cableCount = arc.panelWires.size();
            e.favoriteKey = "dev:" + arc.deviceId + ":" + arc.presetName;
            e.isFavorite = arc.isFavorite || favoriteKeys_.count(e.favoriteKey) > 0;
            e.tagsSummary = arc.isFactory ? "Factory Device" : "User Device (.plugdevpreset)";
            allEntries_.push_back(std::move(e));
        }
    }

    std::set<std::string> cats;
    for (const auto& e : allEntries_)
        cats.insert(e.category);

    const juce::String prevCat = categoryFilter_;
    categoryBox_.clear(juce::dontSendNotification);
    categoryBox_.addItem("All Categories", 1);
    int nextId = 2;
    int selectedId = 1;
    for (const auto& c : cats) {
        categoryBox_.addItem(c, nextId);
        if (prevCat == juce::String(c))
            selectedId = nextId;
        ++nextId;
    }
    categoryBox_.setSelectedId(selectedId, juce::dontSendNotification);
    if (selectedId == 1)
        categoryFilter_ = "All Categories";

    applyFilters();
}

void DevicePresetBrowserOverlay::setFilterTab(FilterTab tab)
{
    activeTab_ = tab;
    tabAllBtn_.setToggleState(tab == FilterTab::All, juce::dontSendNotification);
    tabFactoryBtn_.setToggleState(tab == FilterTab::Factory, juce::dontSendNotification);
    tabUserBtn_.setToggleState(tab == FilterTab::User, juce::dontSendNotification);
    tabFavsBtn_.setToggleState(tab == FilterTab::Favorites, juce::dontSendNotification);
    applyFilters();
}

void DevicePresetBrowserOverlay::setSearchQuery(const juce::String& query)
{
    searchQuery_ = query;
    applyFilters();
}

void DevicePresetBrowserOverlay::setCategoryFilter(const juce::String& category)
{
    categoryFilter_ = category.isEmpty() ? juce::String("All Categories") : category;
    applyFilters();
}

void DevicePresetBrowserOverlay::applyFilters()
{
    filtered_.clear();
    const juce::String q = searchQuery_.trim().toLowerCase();
    for (const auto& e : allEntries_) {
        if (activeTab_ == FilterTab::Factory && !e.isFactoryPatch) continue;
        if (activeTab_ == FilterTab::User && e.isFactoryPatch) continue;
        if (activeTab_ == FilterTab::Favorites && !e.isFavorite) continue;

        if (categoryFilter_ != "All Categories" && categoryFilter_.isNotEmpty()
            && juce::String(e.category) != categoryFilter_) {
            continue;
        }

        if (q.isNotEmpty()) {
            const juce::String hay = (juce::String(e.name) + " " + juce::String(e.category)
                                    + " " + juce::String(e.author) + " " + juce::String(e.tagsSummary))
                                       .toLowerCase();
            if (!hay.contains(q)) continue;
        }
        filtered_.push_back(e);
    }

    listBox_.updateContent();
    if (filtered_.empty()) {
        selectedRow_ = -1;
        listBox_.deselectAllRows();
    } else {
        selectedRow_ = std::clamp(selectedRow_, 0, static_cast<int>(filtered_.size()) - 1);
        listBox_.selectRow(selectedRow_);
    }
    updateDetailsPane();
    repaint();
}

const DevicePresetBrowserOverlay::CatalogEntry* DevicePresetBrowserOverlay::selectedEntry() const noexcept
{
    if (selectedRow_ < 0 || static_cast<size_t>(selectedRow_) >= filtered_.size())
        return nullptr;
    return &filtered_[static_cast<size_t>(selectedRow_)];
}

void DevicePresetBrowserOverlay::selectRow(int row)
{
    if (row < 0 || static_cast<size_t>(row) >= filtered_.size()) {
        selectedRow_ = -1;
        listBox_.deselectAllRows();
    } else {
        selectedRow_ = row;
        listBox_.selectRow(row);
    }
    updateDetailsPane();
}

void DevicePresetBrowserOverlay::updateDetailsPane()
{
    const auto* sel = selectedEntry();
    const bool hasSel = (sel != nullptr);
    const bool isUserDev = hasSel && !sel->isFactoryPatch;

    loadBtn_.setEnabled(hasSel);
    favBtn_.setEnabled(hasSel);
    dupBtn_.setEnabled(isUserDev);
    renameBtn_.setEnabled(isUserDev);
    delBtn_.setEnabled(isUserDev);
    exportBtn_.setEnabled(isUserDev);

    if (!sel) {
        detailTitleLabel_.setText("No preset selected", juce::dontSendNotification);
        detailMetaLabel_.setText("Use Save As... to capture current Perform controls or switch filter tabs.", juce::dontSendNotification);
        detailStatsLabel_.setText("", juce::dontSendNotification);
        favBtn_.setButtonText("Favorite");
        return;
    }

    detailTitleLabel_.setText((sel->isFavorite ? "* " : "") + juce::String(sel->name), juce::dontSendNotification);
    detailMetaLabel_.setText(
        "Type: " + juce::String(sel->isFactoryPatch ? "Factory Patch" : "Device Preset (.plugdevpreset)")
        + "\nCategory: " + juce::String(sel->category)
        + "\nAuthor: " + juce::String(sel->author)
        + "\nDevice ID: " + juce::String(sel->deviceId),
        juce::dontSendNotification);

    const juce::String stats = sel->isFactoryPatch
        ? ("Matches full graph + Perform scene (" + juce::String(filtered_.size()) + " visible)")
        : (juce::String(sel->paramCount) + " controls  |  " + juce::String(sel->cableCount) + " rack cables");
    detailStatsLabel_.setText(stats, juce::dontSendNotification);
    favBtn_.setButtonText(sel->isFavorite ? "Unstar" : "Favorite");
}

bool DevicePresetBrowserOverlay::loadSelected()
{
    const auto* sel = selectedEntry();
    if (!sel) return false;

    if (sel->isFactoryPatch) {
        if (processor_.applyRuntimeFactoryPreset(sel->idOrPath)) {
            // Compiled bank recall: values land on the exposed parameter slots
            // and the fixed graph, so no reload or recompile is needed (7.39).
            if (onPresetApplied)
                onPresetApplied();
            return true;
        }
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            processor_.patchDocument().loadFactoryPreset(sel->idOrPath, processor_.registry());
        }
        processor_.recompileGraph();
    } else if (sel->isUserPreset) {
        UserPresetStore store(processor_.resolvedUserPresetDir());
        UserPresetEntry up;
        if (!store.load(std::filesystem::path(sel->idOrPath), up)
            || !UserPresetStore::applyToProcessor(processor_, up))
            return false;
    } else {
        model::DevicePresetArchive arc;
        if (!model::ModulePackager::loadDevicePreset(std::filesystem::path(sel->idOrPath), arc))
            return false;
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (!model::ModulePackager::applyDevicePresetToScene(processor_.patchDocument(), arc, true))
            return false;
    }
    std::function<void()> onReload;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        onReload = processor_.onPatchReloaded;
    }
    if (onReload)
        onReload();
    if (onPresetApplied)
        onPresetApplied();
    return true;
}

bool DevicePresetBrowserOverlay::toggleFavoriteSelected()
{
    const auto* sel = selectedEntry();
    if (!sel) return false;
    const std::string key = sel->favoriteKey;
    const bool nextFav = !sel->isFavorite;
    if (nextFav) favoriteKeys_.insert(key);
    else favoriteKeys_.erase(key);
    saveFavoritesToDisk();

    if (!sel->isFactoryPatch) {
        if (sel->isUserPreset) {
            const UserPresetStore store(processor_.resolvedUserPresetDir());
            (void)store.setFavorite(std::filesystem::path(sel->idOrPath), nextFav);
        } else {
            model::DevicePresetArchive arc;
            const std::filesystem::path p(sel->idOrPath);
            if (model::ModulePackager::loadDevicePreset(p, arc)) {
                arc.isFavorite = nextFav;
                (void)model::ModulePackager::saveDevicePreset(arc, p);
            }
        }
    }
    refreshCatalog();
    return true;
}

bool DevicePresetBrowserOverlay::saveCurrentAsUserPreset(
    const std::string& presetName,
    const std::string& category,
    const std::string& tags,
    std::string* errOut)
{
    const UserPresetStore store(processor_.resolvedUserPresetDir());
    auto entry = UserPresetStore::captureFromProcessor(processor_, presetName, category, tags);
    std::filesystem::path savedPath;
    if (!store.save(entry, &savedPath, errOut))
        return false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        processor_.patchDocument().scene().activeDevicePresetName = entry.name;
        processor_.patchDocument().scene().activeDevicePresetCategory = entry.category;
    }
    refreshCatalog();
    for (int i = 0; i < static_cast<int>(filtered_.size()); ++i) {
        if (filtered_[static_cast<size_t>(i)].isUserPreset
            && filtered_[static_cast<size_t>(i)].name == entry.name) {
            selectRow(i);
            break;
        }
    }
    return true;
}

bool DevicePresetBrowserOverlay::revealUserPresetFolder() const
{
    const UserPresetStore store(processor_.resolvedUserPresetDir());
    return store.revealFolder();
}

bool DevicePresetBrowserOverlay::saveCurrentPanelAsPreset(
    const std::string& presetName,
    const std::string& category,
    std::string* errOut)
{
    if (!processor_.runtimeConfig().useStudio128Slots)
        return saveCurrentAsUserPreset(presetName, category, "", errOut);
    if (presetName.empty()) {
        if (errOut) *errOut = "Preset name cannot be empty";
        return false;
    }
    model::DevicePresetArchive arc;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        const std::string devId = doc.scene().deviceId.empty() ? doc.name() : doc.scene().deviceId;
        arc = model::ModulePackager::captureDevicePresetFromScene(
            doc, devId, presetName, category.empty() ? "Custom" : category);
        doc.scene().activeDevicePresetName = arc.presetName;
        doc.scene().activeDevicePresetCategory = arc.category;
    }
    const auto destPath = model::ModulePackager::resolveDevicePresetPath(
        libraryRoot_, arc.deviceId, arc.category, arc.presetName);
    if (!model::ModulePackager::saveDevicePreset(arc, destPath, errOut))
        return false;
    refreshCatalog();
    for (int i = 0; i < static_cast<int>(filtered_.size()); ++i) {
        if (!filtered_[static_cast<size_t>(i)].isFactoryPatch
            && filtered_[static_cast<size_t>(i)].name == arc.presetName) {
            selectRow(i);
            break;
        }
    }
    return true;
}

bool DevicePresetBrowserOverlay::duplicateSelected(const std::string& newName, std::string* errOut)
{
    const auto* sel = selectedEntry();
    if (!sel || sel->isFactoryPatch || newName.empty()) {
        if (errOut) *errOut = "Select a user preset to duplicate";
        return false;
    }
    if (sel->isUserPreset) {
        const UserPresetStore store(processor_.resolvedUserPresetDir());
        UserPresetEntry up;
        if (!store.load(std::filesystem::path(sel->idOrPath), up, errOut))
            return false;
        up.name = newName;
        if (!store.save(up, nullptr, errOut))
            return false;
        refreshCatalog();
        return true;
    }
    model::DevicePresetArchive arc;
    if (!model::ModulePackager::loadDevicePreset(std::filesystem::path(sel->idOrPath), arc, errOut))
        return false;
    arc.presetName = newName;
    const auto dest = model::ModulePackager::resolveDevicePresetPath(
        libraryRoot_, arc.deviceId, arc.category, newName);
    if (!model::ModulePackager::saveDevicePreset(arc, dest, errOut))
        return false;
    refreshCatalog();
    return true;
}

bool DevicePresetBrowserOverlay::renameSelected(const std::string& newName, std::string* errOut)
{
    const auto* sel = selectedEntry();
    if (!sel || sel->isFactoryPatch || newName.empty()) {
        if (errOut) *errOut = "Select a user device preset to rename";
        return false;
    }
    if (sel->isUserPreset) {
        const UserPresetStore store(processor_.resolvedUserPresetDir());
        if (!store.rename(std::filesystem::path(sel->idOrPath), newName, nullptr, errOut))
            return false;
        refreshCatalog();
        return true;
    }
    const std::filesystem::path oldPath(sel->idOrPath);
    model::DevicePresetArchive arc;
    if (!model::ModulePackager::loadDevicePreset(oldPath, arc, errOut))
        return false;
    arc.presetName = newName;
    const auto newPath = model::ModulePackager::resolveDevicePresetPath(
        libraryRoot_, arc.deviceId, arc.category, newName);
    if (!model::ModulePackager::saveDevicePreset(arc, newPath, errOut))
        return false;
    if (newPath != oldPath) {
        std::error_code ec;
        std::filesystem::remove(oldPath, ec);
    }
    refreshCatalog();
    return true;
}

bool DevicePresetBrowserOverlay::deleteSelected(std::string* errOut)
{
    const auto* sel = selectedEntry();
    if (!sel || sel->isFactoryPatch) {
        if (errOut) *errOut = "Cannot delete a factory patch";
        return false;
    }
    if (sel->isUserPreset) {
        const UserPresetStore store(processor_.resolvedUserPresetDir());
        const bool ok = store.remove(std::filesystem::path(sel->idOrPath), errOut);
        refreshCatalog();
        return ok;
    }
    std::error_code ec;
    const bool removed = std::filesystem::remove(std::filesystem::path(sel->idOrPath), ec);
    if (!removed && ec && errOut)
        *errOut = ec.message();
    refreshCatalog();
    return removed;
}

void DevicePresetBrowserOverlay::promptSaveAsDialog()
{
    const bool saveAsUserPreset = !processor_.runtimeConfig().useStudio128Slots || (activeTab_ == FilterTab::User);
    auto* aw = new juce::AlertWindow(
        saveAsUserPreset ? "Save User Preset (.plugpreset)" : "Save Device Preset (.plugdevpreset)",
        saveAsUserPreset ? "Saves plugin parameter state into your per-vendor user preset library:"
                         : "Saves Front Panel control values and rack cables:",
        juce::AlertWindow::NoIcon);
    aw->addTextEditor("name", saveAsUserPreset ? "Custom Preset" : "Custom Panel", "Preset Name:");
    aw->addTextEditor("cat", saveAsUserPreset ? "User" : "Custom", "Category:");
    if (saveAsUserPreset)
        aw->addTextEditor("tags", "", "Tags (comma-separated):");
    aw->addButton("Save", 1, juce::KeyPress(juce::KeyPress::returnKey));
    aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    juce::Component::SafePointer<DevicePresetBrowserOverlay> safeThis(this);
    aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, aw, saveAsUserPreset](int r) {
        std::unique_ptr<juce::AlertWindow> cleanup(aw);
        if (r != 1 || !safeThis) return;
        const std::string nm = aw->getTextEditorContents("name").toStdString();
        const std::string cat = aw->getTextEditorContents("cat").toStdString();
        if (saveAsUserPreset) {
            const std::string tags = aw->getTextEditorContents("tags").toStdString();
            (void)safeThis->saveCurrentAsUserPreset(nm, cat, tags);
        } else {
            (void)safeThis->saveCurrentPanelAsPreset(nm, cat);
        }
    }));
}

void DevicePresetBrowserOverlay::promptRenameDialog()
{
    const auto* sel = selectedEntry();
    if (!sel || sel->isFactoryPatch) return;
    auto* aw = new juce::AlertWindow("Rename Preset", "Enter the new preset name:", juce::AlertWindow::NoIcon);
    aw->addTextEditor("name", sel->name, "New Name:");
    aw->addButton("Rename", 1, juce::KeyPress(juce::KeyPress::returnKey));
    aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    juce::Component::SafePointer<DevicePresetBrowserOverlay> safeThis(this);
    aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, aw](int r) {
        std::unique_ptr<juce::AlertWindow> cleanup(aw);
        if (r != 1 || !safeThis) return;
        (void)safeThis->renameSelected(aw->getTextEditorContents("name").toStdString());
    }));
}

void DevicePresetBrowserOverlay::triggerImportDialog()
{
    activeChooser_ = std::make_unique<juce::FileChooser>(
        "Import Preset (.plugpreset / .plugdevpreset)",
        juce::File(libraryRoot_.string()),
        "*.plugpreset;*.plugdevpreset");
    juce::Component::SafePointer<DevicePresetBrowserOverlay> safeThis(this);
    activeChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safeThis](const juce::FileChooser& fc) {
            if (!safeThis) return;
            const auto f = fc.getResult();
            if (!f.existsAsFile()) return;
            const auto srcPath = std::filesystem::path(f.getFullPathName().toStdString());
            if (f.getFileExtension().toLowerCase() == ".plugpreset") {
                const UserPresetStore store(safeThis->processor_.resolvedUserPresetDir());
                UserPresetEntry up;
                if (store.load(srcPath, up)) {
                    (void)store.save(up);
                    safeThis->refreshCatalog();
                }
                return;
            }
            model::DevicePresetArchive arc;
            if (model::ModulePackager::loadDevicePreset(srcPath, arc)) {
                const auto dest = model::ModulePackager::resolveDevicePresetPath(
                    safeThis->libraryRoot_, arc.deviceId, arc.category, arc.presetName);
                (void)model::ModulePackager::saveDevicePreset(arc, dest);
                safeThis->refreshCatalog();
            }
        });
}

void DevicePresetBrowserOverlay::triggerExportDialog()
{
    const auto* sel = selectedEntry();
    if (!sel || sel->isFactoryPatch) return;
    const std::string srcPath = sel->idOrPath;
    const bool isUser = sel->isUserPreset;
    const juce::String ext = isUser ? ".plugpreset" : ".plugdevpreset";
    activeChooser_ = std::make_unique<juce::FileChooser>(
        isUser ? "Export User Preset (.plugpreset)" : "Export Device Preset (.plugdevpreset)",
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
            .getChildFile(juce::String(sel->name) + ext),
        "*" + ext);
    juce::Component::SafePointer<DevicePresetBrowserOverlay> safeThis(this);
    activeChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
        [safeThis, srcPath, isUser](const juce::FileChooser& fc) {
            if (!safeThis) return;
            const auto dst = fc.getResult();
            if (dst == juce::File{}) return;
            if (isUser) {
                std::error_code ec;
                std::filesystem::copy_file(
                    std::filesystem::path(srcPath),
                    std::filesystem::path(dst.getFullPathName().toStdString()),
                    std::filesystem::copy_options::overwrite_existing,
                    ec);
                return;
            }
            model::DevicePresetArchive arc;
            if (model::ModulePackager::loadDevicePreset(std::filesystem::path(srcPath), arc))
                (void)model::ModulePackager::saveDevicePreset(arc, std::filesystem::path(dst.getFullPathName().toStdString()));
        });
}

int DevicePresetBrowserOverlay::getNumRows()
{
    return static_cast<int>(filtered_.size());
}

void DevicePresetBrowserOverlay::paintListBoxItem(
    int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected)
{
    if (rowNumber < 0 || static_cast<size_t>(rowNumber) >= filtered_.size())
        return;
    const auto& e = filtered_[static_cast<size_t>(rowNumber)];

    const auto bg = rowIsSelected
        ? juce::Colour(0xff0e7490u).withAlpha(0.45f)
        : ((rowNumber % 2 == 0) ? juce::Colour(0xff0f172au) : juce::Colour(0xff131d33u));
    g.fillAll(bg);

    g.setColour(e.isFavorite ? juce::Colour(0xfffbbf24u) : juce::Colour(0xff475569u));
    g.setFont(juce::Font(juce::FontOptions(12.0f)));
    g.drawText(e.isFavorite ? "*" : "-", 6, 0, 14, height, juce::Justification::centred);

    const auto badgeCol = e.isFactoryPatch
        ? juce::Colour(0xff22d3eeu)
        : (e.isUserPreset ? juce::Colour(0xffa78bfau) : juce::Colour(0xff34d399u));
    g.setColour(badgeCol.withAlpha(0.18f));
    g.fillRoundedRectangle(24.0f, 5.0f, 52.0f, static_cast<float>(height - 10), 4.0f);
    g.setColour(badgeCol);
    g.setFont(juce::Font(juce::FontOptions(9.5f, juce::Font::bold)));
    g.drawText(e.isFactoryPatch ? "FACTORY" : (e.isUserPreset ? "USER" : "DEVICE"),
               24, 5, 52, height - 10, juce::Justification::centred);

    g.setColour(rowIsSelected ? juce::Colours::white : juce::Colour(0xffe2e8f0u));
    g.setFont(juce::Font(juce::FontOptions(12.0f, juce::Font::bold)));
    const int nameW = std::max(60, width - 168);
    g.drawText(e.name, 84, 0, nameW, height, juce::Justification::centredLeft, true);

    g.setColour(juce::Colour(0xff94a3b8u));
    g.setFont(juce::Font(juce::FontOptions(10.5f)));
    g.drawText(e.category, width - 82, 0, 76, height, juce::Justification::centredRight, true);
}

void DevicePresetBrowserOverlay::selectedRowsChanged(int lastRowSelected)
{
    selectedRow_ = lastRowSelected;
    updateDetailsPane();
}

void DevicePresetBrowserOverlay::listBoxItemDoubleClicked(int row, const juce::MouseEvent&)
{
    selectRow(row);
    loadSelected();
}

void DevicePresetBrowserOverlay::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xe6040914u));
    const auto card = getLocalBounds().reduced(12).toFloat();
    g.setColour(juce::Colour(0xff0b1220u));
    g.fillRoundedRectangle(card, 10.0f);
    g.setColour(juce::Colour(0xff38bdf8u).withAlpha(0.42f));
    g.drawRoundedRectangle(card, 10.0f, 1.2f);
}

void DevicePresetBrowserOverlay::resized()
{
    auto area = getLocalBounds().reduced(22);
    if (area.getWidth() < 240 || area.getHeight() < 180)
        return;

    auto topRow = area.removeFromTop(26);
    closeBtn_.setBounds(topRow.removeFromRight(68));
    topRow.removeFromRight(6);
    titleLabel_.setBounds(topRow);

    area.removeFromTop(6);
    auto tabRow = area.removeFromTop(24);
    const int tabW = std::min(72, std::max(44, (tabRow.getWidth() - 180) / 4));
    tabAllBtn_.setBounds(tabRow.removeFromLeft(tabW));
    tabRow.removeFromLeft(4);
    tabFactoryBtn_.setBounds(tabRow.removeFromLeft(tabW));
    tabRow.removeFromLeft(4);
    tabUserBtn_.setBounds(tabRow.removeFromLeft(tabW));
    tabRow.removeFromLeft(4);
    tabFavsBtn_.setBounds(tabRow.removeFromLeft(tabW));
    tabRow.removeFromLeft(8);
    categoryBox_.setBounds(tabRow);

    area.removeFromTop(6);
    searchBox_.setBounds(area.removeFromTop(26));
    area.removeFromTop(8);

    const int rightW = std::clamp(area.getWidth() / 3, 155, 220);
    auto rightPane = area.removeFromRight(rightW);
    area.removeFromRight(10);
    listBox_.setBounds(area);

    detailTitleLabel_.setBounds(rightPane.removeFromTop(22));
    detailMetaLabel_.setBounds(rightPane.removeFromTop(72));
    detailStatsLabel_.setBounds(rightPane.removeFromTop(22));
    rightPane.removeFromTop(6);

    auto placeBtnRow = [&](juce::TextButton& a, juce::TextButton* b = nullptr) {
        if (rightPane.getHeight() < 26) return;
        auto row = rightPane.removeFromTop(24);
        rightPane.removeFromTop(4);
        if (b == nullptr) {
            a.setBounds(row);
        } else {
            const int half = (row.getWidth() - 4) / 2;
            a.setBounds(row.removeFromLeft(half));
            row.removeFromLeft(4);
            b->setBounds(row);
        }
    };
    placeBtnRow(loadBtn_);
    placeBtnRow(saveAsBtn_, &favBtn_);
    placeBtnRow(dupBtn_, &renameBtn_);
    placeBtnRow(importBtn_, &exportBtn_);
    placeBtnRow(delBtn_, &revealBtn_);
}

bool DevicePresetBrowserOverlay::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey) {
        if (onRequestClose) onRequestClose();
        else setVisible(false);
        return true;
    }
    if (key == juce::KeyPress::upKey && !filtered_.empty()) {
        const int next = std::max(0, selectedRow_ <= 0 ? 0 : selectedRow_ - 1);
        selectRow(next);
        return true;
    }
    if (key == juce::KeyPress::downKey && !filtered_.empty()) {
        const int next = std::min(static_cast<int>(filtered_.size()) - 1, selectedRow_ + 1);
        selectRow(next);
        return true;
    }
    if (key == juce::KeyPress::returnKey && !searchBox_.hasKeyboardFocus(true)) {
        return loadSelected();
    }
    if ((key.getTextCharacter() == 'f' || key.getTextCharacter() == 'F') && !searchBox_.hasKeyboardFocus(true)) {
        return toggleFavoriteSelected();
    }
    return false;
}

std::unique_ptr<juce::AccessibilityHandler> DevicePresetBrowserOverlay::createAccessibilityHandler()
{
    return std::make_unique<OverlayA11yHandler>(*this);
}

} // namespace plugit::runtime
