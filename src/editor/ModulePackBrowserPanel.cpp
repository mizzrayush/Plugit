#include "plugit/editor/ModulePackBrowserPanel.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include <algorithm>
#include <cctype>

namespace plugit::editor {
namespace {

bool icontains(std::string_view hay, std::string_view needle)
{
    if (needle.empty()) return true;
    auto lc = [](unsigned char c) { return static_cast<unsigned char>(std::tolower(c)); };
    return std::search(hay.begin(), hay.end(), needle.begin(), needle.end(),
                       [&](char a, char b) { return lc(static_cast<unsigned char>(a)) == lc(static_cast<unsigned char>(b)); }) != hay.end();
}

} // namespace

ModulePackBrowserPanel::ModulePackBrowserPanel(StudioPreferences& prefs)
    : prefs_(prefs)
{
    auto setupTab = [this](juce::TextButton& b, FilterTab t) {
        b.onClick = [this, t]() { setTab(t); };
        addAndMakeVisible(b);
    };
    setupTab(tabAllBtn_, FilterTab::All);
    setupTab(tabInstalledBtn_, FilterTab::Installed);
    setupTab(tabRackBtn_, FilterTab::Rack);
    setupTab(tabPresetsBtn_, FilterTab::Presets);

    searchEdit_.setTextToShowWhenEmpty("Search modules, packs, or 'rack'...", juce::Colour(theme::kTextMuted));
    searchEdit_.setColour(juce::TextEditor::backgroundColourId, juce::Colour(0xff0d1117));
    searchEdit_.setColour(juce::TextEditor::textColourId, juce::Colours::white);
    searchEdit_.onTextChange = [this]() { applyFilter(); };
    addAndMakeVisible(searchEdit_);

    listBox_.setRowHeight(34);
    listBox_.setColour(juce::ListBox::backgroundColourId, juce::Colour(0xff0d1117));
    addAndMakeVisible(listBox_);

    installPackBtn_.onClick = [this]() { installPackFromChooser(); };
    addAllRackBtn_.onClick = [this]() { bulkExtractAllToRack(); };
    addAndMakeVisible(installPackBtn_);
    addAndMakeVisible(addAllRackBtn_);

    statusLbl_.setFont(juce::FontOptions(11.0f));
    statusLbl_.setColour(juce::Label::textColourId, juce::Colour(theme::kTextMuted));
    addAndMakeVisible(statusLbl_);

    setTab(FilterTab::All);
    refreshLibraryScan();
}

void ModulePackBrowserPanel::setTab(FilterTab t)
{
    activeTab_ = t;
    auto style = [](juce::TextButton& b, bool act) {
        b.setColour(juce::TextButton::buttonColourId, juce::Colour(act ? 0xff0e7490u : 0xff1e293bu));
        b.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
    };
    style(tabAllBtn_, t == FilterTab::All);
    style(tabInstalledBtn_, t == FilterTab::Installed);
    style(tabRackBtn_, t == FilterTab::Rack);
    style(tabPresetsBtn_, t == FilterTab::Presets);
    applyFilter();
}

void ModulePackBrowserPanel::refreshLibraryScan()
{
    allRows_.clear();
    const auto modsRoot = std::filesystem::path(prefs_.resolvedModulesDir().getFullPathName().toStdString());
    const auto libRoot = std::filesystem::path(StudioPreferences::libraryRootDir().getFullPathName().toStdString());

    std::error_code ec;
    if (std::filesystem::is_directory(modsRoot, ec)) {
        auto it = std::filesystem::recursive_directory_iterator(
            modsRoot, std::filesystem::directory_options::skip_permission_denied, ec);
        for (; !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
            const auto& entry = *it;
            std::error_code fEc;
            if (!entry.is_regular_file(fEc) || fEc) continue;
            const auto ext = entry.path().extension().string();
            if (ext == ".plugmod" || ext == ".plugmodpack") {
                model::ModulePackBundle pack;
                bool isRack = false;
                std::string tags = "module";
                if (ext == ".plugmodpack" && model::ModulePackager::loadModulePack(entry.path(), pack)) {
                    for (const auto& tg : pack.packMeta.tags) {
                        tags += " " + tg;
                        if (icontains(tg, "rack")) isRack = true;
                    }
                } else {
                    model::ModulePackager::PackManifest manifest;
                    if (model::ModulePackager::loadPackManifest(entry.path().parent_path(), manifest)) {
                        isRack = manifest.isRackPack;
                        for (const auto& tg : manifest.tags) tags += " " + tg;
                    }
                }
                allRows_.push_back(CatalogRow{
                    entry.path().stem().string(),
                    ext == ".plugmodpack" ? "Module Pack Archive" : "Installed Module",
                    tags,
                    entry.path(),
                    isRack,
                    false
                });
            }
        }
    }

    const auto presetsRoot = libRoot / "Library" / "Modules" / "Presets";
    ec.clear();
    if (std::filesystem::is_directory(presetsRoot, ec)) {
        auto it = std::filesystem::recursive_directory_iterator(
            presetsRoot, std::filesystem::directory_options::skip_permission_denied, ec);
        for (; !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
            const auto& entry = *it;
            std::error_code fEc;
            if (entry.is_regular_file(fEc) && !fEc && entry.path().extension() == ".plugmprst") {
                allRows_.push_back(CatalogRow{
                    entry.path().stem().string(),
                    "Module Preset (" + entry.path().parent_path().filename().string() + ")",
                    "preset module",
                    entry.path(),
                    false,
                    true
                });
            }
        }
    }

    applyFilter();
}

void ModulePackBrowserPanel::applyFilter()
{
    visibleRows_.clear();
    const std::string q = searchEdit_.getText().trim().toStdString();
    for (const auto& r : allRows_) {
        if (activeTab_ == FilterTab::Installed && r.isPreset) continue;
        if (activeTab_ == FilterTab::Rack && (!r.isRack && !icontains(r.tags, "rack"))) continue;
        if (activeTab_ == FilterTab::Presets && !r.isPreset) continue;
        if (!q.empty()) {
            if (!icontains(r.title, q) && !icontains(r.subtitle, q) && !icontains(r.tags, q))
                continue;
        }
        visibleRows_.push_back(r);
    }
    listBox_.updateContent();
    statusLbl_.setText(juce::String(static_cast<int>(visibleRows_.size())) + " items", juce::dontSendNotification);
    repaint();
}

void ModulePackBrowserPanel::installPackFromChooser()
{
    chooser_ = std::make_unique<juce::FileChooser>(
        "Install Plugit Module Pack (.plugmodpack)",
        prefs_.resolvedModulesDir(),
        "*.plugmodpack");
    juce::Component::SafePointer<ModulePackBrowserPanel> safeThis(this);
    chooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safeThis](const juce::FileChooser& fc) {
        if (!safeThis) return;
        const auto res = fc.getResult();
        if (!res.existsAsFile()) return;
        model::ModulePackBundle bundle;
        std::string err;
        const auto path = std::filesystem::path(res.getFullPathName().toStdString());
        if (!model::ModulePackager::loadModulePack(path, bundle, &err)) {
            safeThis->statusLbl_.setText("Install failed: " + juce::String(err), juce::dontSendNotification);
            return;
        }
        std::vector<std::filesystem::path> extracted;
        const auto modsRoot = std::filesystem::path(safeThis->prefs_.resolvedModulesDir().getFullPathName().toStdString());
        if (model::ModulePackager::extractAllToRackModules(bundle, modsRoot, true, extracted, &err)) {
            safeThis->statusLbl_.setText("Installed " + juce::String(static_cast<int>(extracted.size())) + " modules cleanly",
                                         juce::dontSendNotification);
            if (safeThis->onStatus_) safeThis->onStatus_(safeThis->statusLbl_.getText());
            safeThis->refreshLibraryScan();
        } else {
            safeThis->statusLbl_.setText("Extract error: " + juce::String(err), juce::dontSendNotification);
        }
    });
}

void ModulePackBrowserPanel::bulkExtractAllToRack()
{
    const auto modsRoot = std::filesystem::path(prefs_.resolvedModulesDir().getFullPathName().toStdString());
    int count = 0;
    for (const auto& r : allRows_) {
        if (r.path.extension() == ".plugmodpack") {
            model::ModulePackBundle bundle;
            std::vector<std::filesystem::path> out;
            if (model::ModulePackager::loadModulePack(r.path, bundle)
                && model::ModulePackager::extractAllToRackModules(bundle, modsRoot, true, out)) {
                count += static_cast<int>(out.size());
            }
        }
    }
    statusLbl_.setText("Added " + juce::String(count) + " modules to Rack library", juce::dontSendNotification);
    if (onStatus_) onStatus_(statusLbl_.getText());
    refreshLibraryScan();
}

int ModulePackBrowserPanel::getNumRows() { return static_cast<int>(visibleRows_.size()); }

void ModulePackBrowserPanel::paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (row < 0 || static_cast<size_t>(row) >= visibleRows_.size()) return;
    const auto& r = visibleRows_[static_cast<size_t>(row)];
    g.fillAll(selected ? juce::Colour(0xff123c52) : juce::Colour(0xff0d1117));
    g.setColour(r.isPreset ? juce::Colour(0xfff59e0b) : (r.isRack ? juce::Colour(0xff22d3ee) : juce::Colours::white));
    g.setFont(juce::FontOptions(12.0f, juce::Font::bold));
    g.drawText(r.title, 8, 2, w - 16, 16, juce::Justification::centredLeft, true);
    g.setColour(juce::Colour(theme::kTextMuted));
    g.setFont(juce::FontOptions(10.0f));
    g.drawText(r.subtitle, 8, 17, w - 16, 14, juce::Justification::centredLeft, true);
}

void ModulePackBrowserPanel::selectedRowsChanged(int lastRowSelected) { selectedRow_ = lastRowSelected; }

void ModulePackBrowserPanel::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(theme::kBgPanel));
}

void ModulePackBrowserPanel::resized()
{
    auto area = getLocalBounds().reduced(6);
    auto tabs = area.removeFromTop(24);
    const int tw = std::max(40, (tabs.getWidth() - 12) / 4);
    tabAllBtn_.setBounds(tabs.removeFromLeft(tw)); tabs.removeFromLeft(4);
    tabInstalledBtn_.setBounds(tabs.removeFromLeft(tw)); tabs.removeFromLeft(4);
    tabRackBtn_.setBounds(tabs.removeFromLeft(tw)); tabs.removeFromLeft(4);
    tabPresetsBtn_.setBounds(tabs);
    area.removeFromTop(6);

    searchEdit_.setBounds(area.removeFromTop(24));
    area.removeFromTop(6);

    auto bot = area.removeFromBottom(26);
    const int bw = std::max(70, (bot.getWidth() - 8) / 2);
    installPackBtn_.setBounds(bot.removeFromLeft(bw)); bot.removeFromLeft(8);
    addAllRackBtn_.setBounds(bot);
    area.removeFromBottom(4);
    statusLbl_.setBounds(area.removeFromBottom(16));
    area.removeFromBottom(4);
    listBox_.setBounds(area);
}

} // namespace plugit::editor
