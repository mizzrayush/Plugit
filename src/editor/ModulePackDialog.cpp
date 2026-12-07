#include "plugit/editor/ModulePackDialog.h"
#include "plugit/editor/PlugitLookAndFeel.h"

namespace plugit::editor {

ModulePackDialog::ModulePackDialog(
    runtime::PlugitAudioProcessor& processor,
    uint64_t selectedNodeId,
    StudioPreferences* prefs)
    : processor_(processor)
    , selectedNodeId_(selectedNodeId)
    , prefs_(prefs != nullptr ? *prefs : ownedFallbackPrefs_)
{
    titleLbl_.setFont(juce::FontOptions(14.5f, juce::Font::bold));
    titleLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
    addAndMakeVisible(titleLbl_);

    tabPackBtn_.onClick = [this]() { setActiveTab(0); };
    tabBrowserBtn_.onClick = [this]() { setActiveTab(1); };
    tabFactoryBtn_.onClick = [this]() { setActiveTab(2); };
    closeBtn_.onClick = [this]() { if (onDismiss) onDismiss(); };
    for (auto* b : {&tabPackBtn_, &tabBrowserBtn_, &tabFactoryBtn_, &closeBtn_})
        addAndMakeVisible(*b);

    auto setupEd = [this](juce::TextEditor& ed, const juce::String& ph, const juce::String& def) {
        ed.setTextToShowWhenEmpty(ph, theme::live(ThemeToken::SecondaryText));
        ed.setText(def, juce::dontSendNotification);
        addAndMakeVisible(ed);
    };
    setupEd(nameEdit_, "Module / Pack Name", "My Custom Module");
    setupEd(authorEdit_, "Author", "Plugit Studio");
    setupEd(versionEdit_, "Version", "1.0.0");
    setupEd(categoryEdit_, "Category", "Custom Modules");

    exportModBtn_.onClick = [this]() { exportSingleModule(); };
    exportPackBtn_.onClick = [this]() { exportSelectedNodesAsPack(); };
    savePresetBtn_.onClick = [this]() { saveNodePreset(); };
    importBtn_.onClick = [this]() { importModuleOrPack(); };

    for (auto* b : {&exportModBtn_, &exportPackBtn_, &savePresetBtn_, &importBtn_})
        addAndMakeVisible(*b);

    statusLbl_.setFont(11.5f);
    statusLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    statusLbl_.setText("Select a module container or node to package, browse installed packs, or insert one of "
                       + juce::String(model::FactoryModuleLibrary6B::allSpecs().size()) + " factory rack modules.",
                       juce::dontSendNotification);
    addAndMakeVisible(statusLbl_);

    browserPanel_ = std::make_unique<ModulePackBrowserPanel>(prefs_);
    browserPanel_->setOnStatusChanged([this](const juce::String& msg) {
        statusLbl_.setText(msg, juce::dontSendNotification);
    });
    addChildComponent(*browserPanel_);

    rackSelector_ = std::make_unique<RackModulePresetSelector>(
        processor_,
        std::filesystem::path(prefs_.resolvedNodePresetsDir().getFullPathName().toStdString()));
    rackSelector_->onInsertFactoryModule = [this](const std::string& specId) {
        insertFactoryRackModule(specId);
    };
    rackSelector_->onLoadModulePreset = [this](const std::filesystem::path& p) {
        statusLbl_.setText("Loaded preset: " + juce::String(p.filename().string()), juce::dontSendNotification);
        if (onPatchMutated) onPatchMutated();
    };
    addChildComponent(*rackSelector_);

    setActiveTab(0);
}

void ModulePackDialog::setActiveTab(int tabIndex)
{
    activeTab_ = std::clamp(tabIndex, 0, 2);
    auto styleTab = [this](juce::TextButton& b, int idx) {
        const bool on = (activeTab_ == idx);
        b.setToggleState(on, juce::dontSendNotification);
        b.setColour(juce::TextButton::buttonColourId, on ? juce::Colour(0xff103d52u) : theme::live(ThemeToken::Background));
        b.setColour(juce::TextButton::textColourOffId, on ? theme::live(ThemeToken::MainAccent) : theme::live(ThemeToken::SecondaryText));
    };
    styleTab(tabPackBtn_, 0);
    styleTab(tabBrowserBtn_, 1);
    styleTab(tabFactoryBtn_, 2);

    const bool t0 = (activeTab_ == 0);
    nameEdit_.setVisible(t0);
    authorEdit_.setVisible(t0);
    versionEdit_.setVisible(t0);
    categoryEdit_.setVisible(t0);
    exportModBtn_.setVisible(t0);
    exportPackBtn_.setVisible(t0);
    savePresetBtn_.setVisible(t0);
    importBtn_.setVisible(t0);

    if (browserPanel_) browserPanel_->setVisible(activeTab_ == 1);
    if (rackSelector_) rackSelector_->setVisible(activeTab_ == 2);
    resized();
}

void ModulePackDialog::insertFactoryRackModule(const std::string& specId)
{
    std::string resolvedSpecId = specId;
    if (!model::FactoryModuleLibrary6B::findSpec(resolvedSpecId)) {
        for (const auto& s : model::FactoryModuleLibrary6B::allSpecs()) {
            if (s.primaryNodeTypeId == specId || s.secondaryNodeTypeId == specId) {
                resolvedSpecId = s.id;
                break;
            }
        }
    }
    uint64_t nid = 0;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto entry = model::FactoryModuleLibrary6B::buildModuleEntry(resolvedSpecId, processor_.registry());
        nid = model::ModulePackager::instantiatePackagedModule(
            processor_.patchDocument(), processor_.registry(), entry, 260.0f, 180.0f, true);
    }
    if (nid != 0) {
        processor_.recompileGraph();
        if (onPatchMutated) onPatchMutated();
        statusLbl_.setText("Inserted factory module '" + juce::String(specId) + "' as Node #" + juce::String(nid), juce::dontSendNotification);
    } else {
        statusLbl_.setText("Could not instantiate factory module '" + juce::String(specId) + "'.", juce::dontSendNotification);
    }
}

void ModulePackDialog::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xc804070a));
    g.setColour(theme::live(ThemeToken::Surfaces));
    g.fillRoundedRectangle(dialogBounds_.toFloat(), 10.0f);
    g.setColour(theme::live(ThemeToken::Borders));
    g.drawRoundedRectangle(dialogBounds_.toFloat(), 10.0f, 1.2f);
}

void ModulePackDialog::resized()
{
    const int w = std::min(760, std::max(400, getWidth() - 36));
    const int h = std::min(540, std::max(320, getHeight() - 36));
    dialogBounds_ = juce::Rectangle<int>((getWidth() - w) / 2, (getHeight() - h) / 2, w, h);
    auto area = dialogBounds_.reduced(18, 16);

    auto top = area.removeFromTop(26);
    closeBtn_.setBounds(top.removeFromRight(72));
    titleLbl_.setBounds(top);
    area.removeFromTop(8);

    auto tabBar = area.removeFromTop(26);
    const int availW = std::max(240, tabBar.getWidth());
    const int w1 = std::min(130, (availW - 12) / 3);
    const int w2 = std::min(138, (availW - 12) / 3);
    const int w3 = std::max(60, availW - w1 - w2 - 12);
    tabPackBtn_.setBounds(tabBar.removeFromLeft(w1));
    tabBar.removeFromLeft(6);
    tabBrowserBtn_.setBounds(tabBar.removeFromLeft(w2));
    tabBar.removeFromLeft(6);
    tabFactoryBtn_.setBounds(tabBar.removeFromLeft(w3));
    area.removeFromTop(10);

    statusLbl_.setBounds(area.removeFromBottom(22));
    area.removeFromBottom(6);

    if (activeTab_ == 0) {
        auto row1 = area.removeFromTop(26);
        nameEdit_.setBounds(row1.removeFromLeft(area.getWidth() * 2 / 3));
        row1.removeFromLeft(8);
        versionEdit_.setBounds(row1);
        area.removeFromTop(8);

        auto row2 = area.removeFromTop(26);
        authorEdit_.setBounds(row2.removeFromLeft(area.getWidth() / 2));
        row2.removeFromLeft(8);
        categoryEdit_.setBounds(row2);
        area.removeFromTop(14);

        exportModBtn_.setBounds(area.removeFromTop(32));
        area.removeFromTop(8);
        exportPackBtn_.setBounds(area.removeFromTop(32));
        area.removeFromTop(8);
        savePresetBtn_.setBounds(area.removeFromTop(32));
        area.removeFromTop(8);
        importBtn_.setBounds(area.removeFromTop(32));
    } else if (activeTab_ == 1 && browserPanel_) {
        browserPanel_->setBounds(area);
    } else if (activeTab_ == 2 && rackSelector_) {
        rackSelector_->setBounds(area);
    }
}

void ModulePackDialog::exportSingleModule()
{
    chooser_ = std::make_unique<juce::FileChooser>(
        "Export Single Module (.plugmod)",
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile(nameEdit_.getText() + ".plugmod"),
        "*.plugmod");
    juce::Component::SafePointer<ModulePackDialog> safeThis(this);
    chooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
        [safeThis](const juce::FileChooser& fc) {
            if (!safeThis) return;
            const auto f = fc.getResult();
            if (f == juce::File{}) return;
            model::PackagedModuleEntry entry;
            bool found = false;
            std::string err;
            {
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                const auto& doc = safeThis->processor_.patchDocument();
                const auto* nm = doc.findNode(safeThis->selectedNodeId_);
                if (!nm && !doc.nodes().empty()) nm = &doc.nodes().front();
                if (nm) {
                    model::ModuleArchiveMetadata meta;
                    meta.name = safeThis->nameEdit_.getText().toStdString();
                    meta.author = safeThis->authorEdit_.getText().toStdString();
                    meta.version = safeThis->versionEdit_.getText().toStdString();
                    meta.category = safeThis->categoryEdit_.getText().toStdString();
                    entry = model::ModulePackager::captureNodeAsModule(*nm, doc, std::move(meta));
                    found = true;
                }
            }
            if (!found) {
                safeThis->statusLbl_.setText("No node available to package.", juce::dontSendNotification);
                return;
            }
            const bool ok = model::ModulePackager::saveSingleModule(entry, std::filesystem::path(f.getFullPathName().toStdString()), &err);
            safeThis->statusLbl_.setText(ok ? ("Exported: " + f.getFileName()) : juce::String(err), juce::dontSendNotification);
        });
}

void ModulePackDialog::exportSelectedNodesAsPack()
{
    chooser_ = std::make_unique<juce::FileChooser>(
        "Export Module Pack (.plugmodpack)",
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile(nameEdit_.getText() + ".plugmodpack"),
        "*.plugmodpack");
    juce::Component::SafePointer<ModulePackDialog> safeThis(this);
    chooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
        [safeThis](const juce::FileChooser& fc) {
            if (!safeThis) return;
            const auto f = fc.getResult();
            if (f == juce::File{}) return;
            model::ModulePackBundle pack;
            pack.packMeta.name = safeThis->nameEdit_.getText().toStdString();
            pack.packMeta.author = safeThis->authorEdit_.getText().toStdString();
            pack.packMeta.version = safeThis->versionEdit_.getText().toStdString();
            pack.packMeta.category = safeThis->categoryEdit_.getText().toStdString();
            {
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                const auto& doc = safeThis->processor_.patchDocument();
                for (const auto& n : doc.nodes()) {
                    if (n.subgraph || n.id == safeThis->selectedNodeId_) {
                        model::ModuleArchiveMetadata m = pack.packMeta;
                        m.name = n.label.empty() ? n.typeId : n.label;
                        pack.modules.push_back(model::ModulePackager::captureNodeAsModule(n, doc, std::move(m)));
                    }
                }
            }
            std::string err;
            const bool ok = !pack.modules.empty()
                && model::ModulePackager::saveModulePack(pack, std::filesystem::path(f.getFullPathName().toStdString()), &err);
            safeThis->statusLbl_.setText(ok ? ("Bundled " + juce::String(pack.modules.size()) + " modules -> " + f.getFileName())
                                            : (pack.modules.empty() ? "No container or selected nodes to bundle." : juce::String(err)),
                                         juce::dontSendNotification);
        });
}

void ModulePackDialog::saveNodePreset()
{
    const auto presetsDir = prefs_.resolvedNodePresetsDir();
    presetsDir.createDirectory();
    chooser_ = std::make_unique<juce::FileChooser>(
        "Save Node Preset (.plugmprst)",
        presetsDir.getChildFile(nameEdit_.getText() + ".plugmprst"),
        "*.plugmprst");
    juce::Component::SafePointer<ModulePackDialog> safeThis(this);
    chooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
        [safeThis](const juce::FileChooser& fc) {
            if (!safeThis) return;
            const auto f = fc.getResult();
            if (f == juce::File{}) return;
            bool ok = false;
            std::string err;
            {
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                const auto& doc = safeThis->processor_.patchDocument();
                if (const auto* nm = doc.findNode(safeThis->selectedNodeId_)) {
                    ok = model::ModulePackager::saveModulePreset(*nm, safeThis->nameEdit_.getText().toStdString(),
                                                                 std::filesystem::path(f.getFullPathName().toStdString()), &err);
                } else {
                    err = "Select a node first.";
                }
            }
            safeThis->statusLbl_.setText(ok ? ("Saved preset: " + f.getFileName()) : juce::String(err), juce::dontSendNotification);
        });
}

void ModulePackDialog::importModuleOrPack()
{
    chooser_ = std::make_unique<juce::FileChooser>(
        "Import .plugmod / .plugmodpack",
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory),
        "*.plugmod;*.plugmodpack");
    juce::Component::SafePointer<ModulePackDialog> safeThis(this);
    chooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safeThis](const juce::FileChooser& fc) {
            if (!safeThis) return;
            const auto f = fc.getResult();
            if (!f.existsAsFile()) return;
            const auto path = std::filesystem::path(f.getFullPathName().toStdString());
            std::string err;
            int added = 0;
            if (f.hasFileExtension(".plugmod")) {
                model::PackagedModuleEntry entry;
                if (model::ModulePackager::loadSingleModule(path, entry, &err)) {
                    std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                    if (model::ModulePackager::instantiatePackagedModule(
                            safeThis->processor_.patchDocument(), safeThis->processor_.registry(), entry, 280.0f, 180.0f, true) != 0)
                        ++added;
                }
            } else {
                model::ModulePackBundle bundle;
                if (model::ModulePackager::loadModulePack(path, bundle, &err)) {
                    std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                    float x = 220.0f;
                    for (const auto& m : bundle.modules) {
                        if (model::ModulePackager::instantiatePackagedModule(
                                safeThis->processor_.patchDocument(), safeThis->processor_.registry(), m, x, 180.0f, true) != 0)
                            ++added;
                        x += 220.0f;
                    }
                }
            }
            if (added > 0) {
                safeThis->processor_.recompileGraph();
                if (safeThis->onPatchMutated) safeThis->onPatchMutated();
                safeThis->statusLbl_.setText("Imported " + juce::String(added) + " module(s).", juce::dontSendNotification);
            } else {
                safeThis->statusLbl_.setText(err.empty() ? "No compatible modules found." : juce::String(err), juce::dontSendNotification);
            }
        });
}

} // namespace plugit::editor
