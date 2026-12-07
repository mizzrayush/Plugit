#include "plugit/editor/ModulesDrawerComponent.h"
#include "plugit/editor/StudioAccessibility.h"
#include "plugit/model/FactoryLibraryInstaller.h"
#include <algorithm>
#include <cctype>

namespace plugit::editor {
namespace {

std::string lowerExtOf(const std::filesystem::path& p)
{
    auto ext = p.extension().string();
    for (char& ch : ext)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return ext;
}

bool isAcceptedModuleDropFile(const juce::String& pathStr)
{
    const auto p = std::filesystem::path(pathStr.toStdString());
    const auto ext = lowerExtOf(p);
    return ext == ".plugmod" || ext == ".plugmodpack" || ext == ".plugsubgraph";
}

} // namespace

bool ModulesDrawerComponent::isInterestedInFileDrag(const juce::StringArray& files)
{
    for (const auto& f : files) {
        if (isAcceptedModuleDropFile(f))
            return true;
    }
    return false;
}

void ModulesDrawerComponent::fileDragEnter(const juce::StringArray&, int, int)
{
    fileDragHover_ = true;
    repaint();
}

void ModulesDrawerComponent::fileDragExit(const juce::StringArray&)
{
    fileDragHover_ = false;
    repaint();
}

void ModulesDrawerComponent::filesDropped(const juce::StringArray& files, int, int)
{
    fileDragHover_ = false;
    int installedCount = 0;
    for (const auto& path : files) {
        if (installArchiveFile(juce::File(path)))
            ++installedCount;
    }
    refreshCatalog(false);
    if (installedCount > 0) {
        StudioAccessibility::announce(
            *this,
            "Installed " + juce::String(installedCount) + " module archive(s) into library.",
            true);
    }
    repaint();
}

void ModulesDrawerComponent::paintOverChildren(juce::Graphics& g)
{
    if (!fileDragHover_)
        return;
    const auto b = getLocalBounds().reduced(6).toFloat();
    g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.18f));
    g.fillRoundedRectangle(b, 8.0f);
    g.setColour(theme::live(ThemeToken::MainAccent));
    g.drawRoundedRectangle(b, 8.0f, 2.0f);
    g.setFont(juce::FontOptions(12.5f, juce::Font::bold));
    g.drawText("Drop .plugmod / .plugmodpack / .plugsubgraph to Install", b, juce::Justification::centred, true);
}

bool ModulesDrawerComponent::installArchiveFile(const juce::File& file)
{
    if (!file.existsAsFile())
        return false;

    const auto srcPath = std::filesystem::path(file.getFullPathName().toStdString());
    const auto ext = lowerExtOf(srcPath);
    if (ext == ".plugmod") {
        model::PackagedModuleEntry mod;
        if (!model::ModulePackager::loadSingleModule(srcPath, mod))
            return false;
        const auto dstDir = prefs_.resolvedModulesDir();
        dstDir.createDirectory();
        const auto dst = std::filesystem::path(dstDir.getChildFile(file.getFileName()).getFullPathName().toStdString());
        return model::ModulePackager::saveSingleModule(mod, dst);
    }
    if (ext == ".plugmodpack") {
        model::ModulePackBundle bundle;
        if (!model::ModulePackager::loadModulePack(srcPath, bundle))
            return false;
        const auto dstDir = prefs_.resolvedModulesDir();
        dstDir.createDirectory();
        const auto dstRoot = std::filesystem::path(dstDir.getFullPathName().toStdString());
        if (!model::ModulePackager::saveModulePack(bundle, dstRoot / srcPath.filename()))
            return false;
        std::vector<std::filesystem::path> extracted;
        (void)model::ModulePackager::extractAllToRackModules(bundle, dstRoot, true, extracted);
        return true;
    }
    if (ext == ".plugsubgraph") {
        const auto dstDir = prefs_.resolvedSubgraphsDir();
        dstDir.createDirectory();
        const auto target = dstDir.getChildFile(file.getFileName());
        if (file == target) return true;
        return file.copyFileTo(target);
    }
    return false;
}

bool ModulesDrawerComponent::installFactoryLibrary(bool forceReinstall)
{
    const auto dstDir = prefs_.resolvedModulesDir();
    dstDir.createDirectory();
    const auto presetsDir = prefs_.resolvedNodePresetsDir();
    presetsDir.createDirectory();
    const auto rootPath = std::filesystem::path(dstDir.getFullPathName().toStdString());
    const auto presetsPath = std::filesystem::path(presetsDir.getFullPathName().toStdString());
    model::FactoryLibraryInstallReport report;
    const bool ok = forceReinstall
        ? model::FactoryLibraryInstaller::forceReinstall(rootPath, processor_.registry(), &report, nullptr, presetsPath)
        : model::FactoryLibraryInstaller::installIfNeeded(rootPath, processor_.registry(), &report, nullptr, presetsPath);
    refreshCatalog(false);
    if (ok) {
        StudioAccessibility::announce(
            *this,
            "Factory packs synced (" + juce::String(report.modulesWritten) + " modules).",
            true);
    }
    return ok;
}

bool ModulesDrawerComponent::duplicateUserModule(const std::filesystem::path& srcPath, const std::string& newName)
{
    if (newName.empty()) return false;
    model::PackagedModuleEntry entry;
    if (!model::ModulePackager::loadSingleModule(srcPath, entry))
        return false;
    entry.meta.name = newName;
    entry.meta.id = entry.meta.id + "_copy";
    std::string safeName = newName;
    for (char& ch : safeName) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')
                     || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == ' ';
        if (!ok) ch = '_';
    }
    const auto dst = srcPath.parent_path() / (safeName + ".plugmod");
    if (!model::ModulePackager::saveSingleModule(entry, dst))
        return false;
    refreshCatalog(false);
    return true;
}

bool ModulesDrawerComponent::renameUserModule(const std::filesystem::path& srcPath, const std::string& newName)
{
    if (newName.empty()) return false;
    model::PackagedModuleEntry entry;
    if (!model::ModulePackager::loadSingleModule(srcPath, entry))
        return false;
    entry.meta.name = newName;
    std::string safeName = newName;
    for (char& ch : safeName) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')
                     || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == ' ';
        if (!ok) ch = '_';
    }
    const auto dst = srcPath.parent_path() / (safeName + ".plugmod");
    if (!model::ModulePackager::saveSingleModule(entry, dst))
        return false;
    if (dst != srcPath) {
        std::error_code ec;
        std::filesystem::remove(srcPath, ec);
    }
    refreshCatalog(false);
    return true;
}

bool ModulesDrawerComponent::deleteUserModule(const std::filesystem::path& srcPath)
{
    std::error_code ec;
    const bool ok = std::filesystem::remove(srcPath, ec);
    refreshCatalog(false);
    return ok;
}

void ModulesDrawerComponent::showCardContextMenu(const ModuleCardEntry& entry, juce::Point<int> screenPos)
{
    juce::PopupMenu m;
    m.addItem(1, "Insert Module on Canvas");
    m.addItem(2, prefs_.isFavorite(entry.id) ? "Remove Favorite" : "Add to Favorites");
    if (entry.isFactory)
        m.addItem(3, "Open Module Help / Spec...");
    if (!entry.isFactory && entry.kind != model::ModuleItemKind::Subgraph && !entry.sourcePath.empty()
        && lowerExtOf(entry.sourcePath) == ".plugmod") {
        m.addSeparator();
        m.addItem(5, "Duplicate User Module");
        m.addItem(6, "Rename User Module...");
        m.addItem(7, "Delete User Module");
    }
    m.addSeparator();
    m.addItem(4, "Open Module Packager...");
    m.addItem(8, "Reinstall 8 Factory Packs (64 Modules)");

    juce::Component::SafePointer<ModulesDrawerComponent> safeThis(this);
    m.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea({screenPos.x, screenPos.y, 1, 1}),
                    [safeThis, entry](int r) {
        if (!safeThis || r <= 0) return;
        if (r == 1) {
            if (entry.isFactory && safeThis->onInsertFactoryModule)
                safeThis->onInsertFactoryModule(entry.id);
            else if (entry.kind == model::ModuleItemKind::Subgraph && safeThis->onImportSubgraph)
                safeThis->onImportSubgraph(entry.sourcePath);
            else if (!entry.isFactory && safeThis->onInsertPackagedModule)
                safeThis->onInsertPackagedModule(entry.sourcePath, entry.id);
        } else if (r == 2) {
            safeThis->prefs_.toggleFavorite(entry.id);
            safeThis->prefs_.save();
            safeThis->rebuildVisibleDisplayRows();
        } else if (r == 3 && entry.isFactory && safeThis->onOpenModuleHelp) {
            safeThis->onOpenModuleHelp(entry.id);
        } else if (r == 4 && safeThis->onOpenPackager) {
            safeThis->onOpenPackager();
        } else if (r == 5) {
            (void)safeThis->duplicateUserModule(entry.sourcePath, entry.name + " Copy");
        } else if (r == 6) {
            auto* aw = new juce::AlertWindow("Rename Module", "Enter new module title:", juce::AlertWindow::NoIcon, safeThis.getComponent());
            aw->addTextEditor("name", entry.name, "Module Name:");
            aw->addButton("Rename", 1, juce::KeyPress(juce::KeyPress::returnKey));
            aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
            const auto sp = entry.sourcePath;
            aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, aw, sp](int btn) {
                std::unique_ptr<juce::AlertWindow> holder(aw);
                if (safeThis && btn == 1)
                    (void)safeThis->renameUserModule(sp, aw->getTextEditorContents("name").trim().toStdString());
            }), false);
        } else if (r == 7) {
            (void)safeThis->deleteUserModule(entry.sourcePath);
        } else if (r == 8) {
            (void)safeThis->installFactoryLibrary(true);
        }
    });
}

} // namespace plugit::editor
