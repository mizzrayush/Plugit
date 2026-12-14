#include "plugit/editor/SceneWebUiEditorPanel.h"
#include "plugit/editor/StudioPreferences.h"
#include "plugit/runtime/WebViewSceneHost.h"
#include <algorithm>
#include <cctype>

namespace plugit::editor {

namespace {

void configureDarkCodeEditor(juce::CodeEditorComponent& ed)
{
    ed.setFont(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), 12.2f, juce::Font::plain));
    ed.setColour(juce::CodeEditorComponent::backgroundColourId, juce::Colour(0xff0b1117u));
    ed.setColour(juce::CodeEditorComponent::defaultTextColourId, juce::Colour(0xffe6edf3u));
    ed.setColour(juce::CodeEditorComponent::lineNumberBackgroundId, juce::Colour(0xff101720u));
    ed.setColour(juce::CodeEditorComponent::lineNumberTextId, juce::Colour(0xff6e7681u));
    ed.setColour(juce::CaretComponent::caretColourId, juce::Colour(0xff38bdf8u));
    ed.setTabSize(2, true);

    juce::CodeEditorComponent::ColourScheme cs;
    cs.set("Error",             juce::Colour(0xffff7b72u));
    cs.set("Comment",           juce::Colour(0xff8b949eu));
    cs.set("Keyword",           juce::Colour(0xffff7b72u));
    cs.set("Operator",          juce::Colour(0xffc9d1d9u));
    cs.set("Identifier",        juce::Colour(0xffe6edf3u));
    cs.set("Integer",           juce::Colour(0xffa5d6ffu));
    cs.set("Float",             juce::Colour(0xffa5d6ffu));
    cs.set("String",            juce::Colour(0xff7ee787u));
    cs.set("Bracket",           juce::Colour(0xffd2a8ffu));
    cs.set("Punctuation",       juce::Colour(0xffc9d1d9u));
    cs.set("Preprocessor Text", juce::Colour(0xffffa657u));
    ed.setColourScheme(cs);
}

constexpr std::array<const char*, 3> kWebFileNames = {"index.html", "styles.css", "app.js"};
constexpr std::array<const char*, 3> kWebFileGlobs = {"*.html;*.htm", "*.css", "*.js;*.mjs"};

juce::File resolveWebUiFile(const juce::File& dir, size_t slot)
{
    const juce::File exact = dir.getChildFile(kWebFileNames[slot]);
    if (exact.existsAsFile())
        return exact;
    auto matches = dir.findChildFiles(juce::File::findFiles, false, kWebFileGlobs[slot]);
    matches.sort();
    return matches.isEmpty() ? juce::File() : matches.getFirst();
}

std::string sanitizeSlug(std::string_view raw)
{
    std::string out;
    out.reserve(raw.size());
    for (char c : raw) {
        const auto uc = static_cast<unsigned char>(c);
        out.push_back((std::isalnum(uc) || c == '-' || c == '_') ? c : '_');
    }
    return out.empty() ? std::string("webui_patch") : out;
}

} // namespace

SceneWebUiEditorPanel::SceneWebUiEditorPanel(runtime::PlugitAudioProcessor& processor)
    : processor_(processor)
{
    headerLbl_.setFont(juce::FontOptions(13.0f, juce::Font::bold));
    headerLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff22d3eeu));
    addAndMakeVisible(headerLbl_);

    const bool sdkOk = runtime::WebViewSceneHost::isWebView2SdkCompiled();
    sdkStatusLbl_.setText(sdkOk ? "WebView2 SDK Ready" : "Fallback Mode", juce::dontSendNotification);
    sdkStatusLbl_.setFont(juce::FontOptions(10.5f, juce::Font::bold));
    sdkStatusLbl_.setJustificationType(juce::Justification::centredRight);
    sdkStatusLbl_.setColour(juce::Label::textColourId,
                            juce::Colour(sdkOk ? 0xff34d399u : 0xfffbbf24u));
    addAndMakeVisible(sdkStatusLbl_);

    useWebViewToggle_.setColour(juce::ToggleButton::textColourId, juce::Colour(0xffe6edf3u));
    useWebViewToggle_.onClick = [this]() {
        if (!syncing_)
            applyToScene();
    };
    addAndMakeVisible(useWebViewToggle_);

    const auto& templates = starterTemplates();
    for (size_t i = 0; i < templates.size(); ++i)
        templateCombo_.addItem(templates[i].name, static_cast<int>(i) + 1);
    templateCombo_.setSelectedId(1, juce::dontSendNotification);
    addAndMakeVisible(templateCombo_);

    auto styleBtn = [this](juce::TextButton& b, uint32_t bg = 0xff1f2733u, uint32_t fg = 0xffe6edf3u) {
        b.setColour(juce::TextButton::buttonColourId, juce::Colour(bg));
        b.setColour(juce::TextButton::textColourOffId, juce::Colour(fg));
        addAndMakeVisible(b);
    };
    styleBtn(loadTemplateBtn_, 0xff182634u, 0xff38bdf8u);
    loadTemplateBtn_.onClick = [this]() {
        const int idx = templateCombo_.getSelectedId() - 1;
        const auto& ts = starterTemplates();
        if (idx >= 0 && static_cast<size_t>(idx) < ts.size())
            applyTemplateById(ts[static_cast<size_t>(idx)].id);
    };

    styleBtn(htmlTabBtn_);
    styleBtn(cssTabBtn_);
    styleBtn(jsTabBtn_);
    htmlTabBtn_.onClick = [this]() { setActiveTab(0); };
    cssTabBtn_.onClick  = [this]() { setActiveTab(1); };
    jsTabBtn_.onClick   = [this]() { setActiveTab(2); };

    styleBtn(applyReloadBtn_, 0xff103d52u, 0xff22d3eeu);
    applyReloadBtn_.onClick = [this]() { applyToScene(); };

    styleBtn(filesSyncBtn_, 0xff1f2733u, 0xffe6edf3u);
    filesSyncBtn_.setTooltip("Import/Export HTML, CSS, JS & Live External Editor Sync");
    filesSyncBtn_.onClick = [this]() { showFilesMenu(); };

    statusLbl_.setFont(juce::FontOptions(10.5f, juce::Font::plain));
    statusLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff94a3b8u));
    addAndMakeVisible(statusLbl_);

    htmlEditor_ = std::make_unique<juce::CodeEditorComponent>(htmlDoc_, &tokeniser_);
    cssEditor_  = std::make_unique<juce::CodeEditorComponent>(cssDoc_,  &tokeniser_);
    jsEditor_   = std::make_unique<juce::CodeEditorComponent>(jsDoc_,   &tokeniser_);
    configureDarkCodeEditor(*htmlEditor_);
    configureDarkCodeEditor(*cssEditor_);
    configureDarkCodeEditor(*jsEditor_);
    addChildComponent(*htmlEditor_);
    addChildComponent(*cssEditor_);
    addChildComponent(*jsEditor_);

    setActiveTab(0);
    refreshFromScene();
}

SceneWebUiEditorPanel::~SceneWebUiEditorPanel()
{
    stopTimer();
}

void SceneWebUiEditorPanel::setActiveTab(int tabIdx)
{
    activeTab_ = std::clamp(tabIdx, 0, 2);
    auto mark = [&](juce::TextButton& b, bool active) {
        b.setColour(juce::TextButton::buttonColourId, juce::Colour(active ? 0xff103d52u : 0xff1e242eu));
        b.setColour(juce::TextButton::textColourOffId, juce::Colour(active ? 0xff22d3eeu : 0xff9ca3afu));
    };
    mark(htmlTabBtn_, activeTab_ == 0);
    mark(cssTabBtn_,  activeTab_ == 1);
    mark(jsTabBtn_,   activeTab_ == 2);
    if (htmlEditor_) htmlEditor_->setVisible(activeTab_ == 0);
    if (cssEditor_)  cssEditor_->setVisible(activeTab_ == 1);
    if (jsEditor_)   jsEditor_->setVisible(activeTab_ == 2);
}

void SceneWebUiEditorPanel::refreshFromScene()
{
    syncing_ = true;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& sc = processor_.patchDocument().scene();
        useWebViewToggle_.setToggleState(sc.useWebViewUi, juce::dontSendNotification);
        if (htmlDoc_.getAllContent().toStdString() != sc.webUiHtml)
            htmlDoc_.replaceAllContent(sc.webUiHtml);
        if (cssDoc_.getAllContent().toStdString() != sc.webUiCss)
            cssDoc_.replaceAllContent(sc.webUiCss);
        if (jsDoc_.getAllContent().toStdString() != sc.webUiJs)
            jsDoc_.replaceAllContent(sc.webUiJs);
    }
    syncing_ = false;
}

void SceneWebUiEditorPanel::applyToScene()
{
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        doc.commitHistoryCheckpoint("Edit WebView2 Scene UI");
        auto& sc = doc.scene();
        sc.useWebViewUi = useWebViewToggle_.getToggleState();
        sc.webUiHtml = htmlDoc_.getAllContent().toStdString();
        sc.webUiCss  = cssDoc_.getAllContent().toStdString();
        sc.webUiJs   = jsDoc_.getAllContent().toStdString();
    }
    statusLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff34d399u));
    statusLbl_.setText(useWebViewToggle_.getToggleState() ? "WebView2 Active" : "Native Canvas Active",
                       juce::dontSendNotification);
    if (watchingExternal_ && !suppressingWatchedWrite_)
        syncEditorToWatchedFiles();
    if (onWebUiChanged)
        onWebUiChanged();
}

bool SceneWebUiEditorPanel::applyTemplateById(std::string_view id)
{
    const auto* tpl = findTemplate(id);
    if (!tpl)
        return false;
    syncing_ = true;
    useWebViewToggle_.setToggleState(true, juce::dontSendNotification);
    htmlDoc_.replaceAllContent(tpl->html);
    cssDoc_.replaceAllContent(tpl->css);
    jsDoc_.replaceAllContent(tpl->js);
    syncing_ = false;
    applyToScene();
    statusLbl_.setText("Loaded: " + juce::String(tpl->name), juce::dontSendNotification);
    return true;
}

void SceneWebUiEditorPanel::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff141920u));
}

void SceneWebUiEditorPanel::resized()
{
    auto area = getLocalBounds().reduced(10, 8);
    auto top = area.removeFromTop(22);
    sdkStatusLbl_.setBounds(top.removeFromRight(118));
    headerLbl_.setBounds(top);
    area.removeFromTop(6);

    useWebViewToggle_.setBounds(area.removeFromTop(24));
    area.removeFromTop(6);

    auto tplRow = area.removeFromTop(24);
    loadTemplateBtn_.setBounds(tplRow.removeFromRight(std::min(104, tplRow.getWidth() / 2)));
    tplRow.removeFromRight(6);
    templateCombo_.setBounds(tplRow);
    area.removeFromTop(8);

    auto tabRow = area.removeFromTop(24);
    const int tw = std::max(44, (tabRow.getWidth() - 12) / 3);
    htmlTabBtn_.setBounds(tabRow.removeFromLeft(tw));
    tabRow.removeFromLeft(6);
    cssTabBtn_.setBounds(tabRow.removeFromLeft(tw));
    tabRow.removeFromLeft(6);
    jsTabBtn_.setBounds(tabRow);
    area.removeFromTop(6);

    statusLbl_.setBounds(area.removeFromBottom(16));
    area.removeFromBottom(4);
    auto actions = area.removeFromBottom(26);
    const int btnW = std::max(60, (actions.getWidth() - 8) / 2);
    applyReloadBtn_.setBounds(actions.removeFromLeft(btnW));
    actions.removeFromLeft(8);
    filesSyncBtn_.setBounds(actions);
    area.removeFromBottom(6);

    if (htmlEditor_) htmlEditor_->setBounds(area);
    if (cssEditor_)  cssEditor_->setBounds(area);
    if (jsEditor_)   jsEditor_->setBounds(area);
}

void SceneWebUiEditorPanel::showFilesMenu()
{
    juce::PopupMenu m;
    m.addItem(1, "Edit Outside (Live Sync)", true, watchingExternal_);
    m.addItem(2, "Open External Folder", watchingExternal_ && watchedDir_.isDirectory());
    m.addSeparator();
    m.addItem(3, "Import Folder (index.html / styles.css / app.js)...");
    m.addItem(4, "Import Single File (.html / .css / .js)...");
    m.addSeparator();
    m.addItem(5, "Export HTML / CSS / JS to Folder...");

    juce::Component::SafePointer<SceneWebUiEditorPanel> safeThis(this);
    m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&filesSyncBtn_), [safeThis](int r) {
        if (!safeThis || r <= 0) return;
        if (r == 1) safeThis->toggleEditOutside();
        else if (r == 2 && safeThis->watchedDir_.isDirectory()) safeThis->watchedDir_.startAsProcess();
        else if (r == 3) safeThis->triggerImportFolder();
        else if (r == 4) safeThis->triggerImportSingleFile();
        else if (r == 5) safeThis->triggerExportFolder();
    });
}

bool SceneWebUiEditorPanel::exportToDirectory(const juce::File& dir)
{
    if (!dir.createDirectory()) return false;
    juce::CodeDocument* docs[3] = {&htmlDoc_, &cssDoc_, &jsDoc_};
    for (size_t i = 0; i < 3; ++i) {
        if (!dir.getChildFile(kWebFileNames[i]).replaceWithText(docs[i]->getAllContent()))
            return false;
    }
    statusLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff34d399u));
    statusLbl_.setText("Exported HTML/CSS/JS -> " + dir.getFileName(), juce::dontSendNotification);
    return true;
}

int SceneWebUiEditorPanel::importFromDirectory(const juce::File& dir)
{
    if (!dir.isDirectory()) return 0;
    juce::CodeDocument* docs[3] = {&htmlDoc_, &cssDoc_, &jsDoc_};
    int imported = 0;
    syncing_ = true;
    for (size_t i = 0; i < 3; ++i) {
        if (const juce::File f = resolveWebUiFile(dir, i); f.existsAsFile()) {
            docs[i]->replaceAllContent(f.loadFileAsString());
            ++imported;
        }
    }
    syncing_ = false;
    if (imported > 0) {
        useWebViewToggle_.setToggleState(true, juce::dontSendNotification);
        applyToScene();
        statusLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff38bdf8u));
        statusLbl_.setText("Imported " + juce::String(imported) + " file(s) from " + dir.getFileName(), juce::dontSendNotification);
    } else {
        statusLbl_.setColour(juce::Label::textColourId, juce::Colour(0xfffbbf24u));
        statusLbl_.setText("No .html, .css, or .js files found in folder", juce::dontSendNotification);
    }
    return imported;
}

void SceneWebUiEditorPanel::triggerImportFolder()
{
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Import WebView2 Folder (index.html / styles.css / app.js)",
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory));
    juce::Component::SafePointer<SceneWebUiEditorPanel> safeThis(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
        [safeThis](const juce::FileChooser& fc) {
            if (safeThis && fc.getResult().isDirectory()) safeThis->importFromDirectory(fc.getResult());
        });
}

void SceneWebUiEditorPanel::triggerImportSingleFile()
{
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Import HTML, CSS, or JS File",
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory), "*.html;*.htm;*.css;*.js;*.mjs");
    juce::Component::SafePointer<SceneWebUiEditorPanel> safeThis(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safeThis](const juce::FileChooser& fc) {
            if (!safeThis) return;
            const juce::File f = fc.getResult();
            if (!f.existsAsFile()) return;
            const juce::String ext = f.getFileExtension().toLowerCase();
            const int tab = (ext == ".html" || ext == ".htm") ? 0 : (ext == ".css" ? 1 : ((ext == ".js" || ext == ".mjs") ? 2 : -1));
            if (tab < 0) return;
            juce::CodeDocument* docs[3] = {&safeThis->htmlDoc_, &safeThis->cssDoc_, &safeThis->jsDoc_};
            safeThis->syncing_ = true;
            docs[tab]->replaceAllContent(f.loadFileAsString());
            safeThis->syncing_ = false;
            safeThis->setActiveTab(tab);
            safeThis->useWebViewToggle_.setToggleState(true, juce::dontSendNotification);
            safeThis->applyToScene();
            safeThis->statusLbl_.setText("Imported " + f.getFileName(), juce::dontSendNotification);
        });
}

void SceneWebUiEditorPanel::triggerExportFolder()
{
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Export HTML / CSS / JS to Folder",
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory));
    juce::Component::SafePointer<SceneWebUiEditorPanel> safeThis(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
        [safeThis](const juce::FileChooser& fc) {
            if (safeThis && fc.getResult() != juce::File()) safeThis->exportToDirectory(fc.getResult());
        });
}

void SceneWebUiEditorPanel::syncEditorToWatchedFiles()
{
    if (!watchingExternal_ || !watchedDir_.isDirectory()) return;
    juce::CodeDocument* docs[3] = {&htmlDoc_, &cssDoc_, &jsDoc_};
    for (size_t i = 0; i < 3; ++i) {
        const juce::String text = docs[i]->getAllContent();
        if (watchedFiles_[i].existsAsFile() && watchedFiles_[i].loadFileAsString() == text) continue;
        watchedFiles_[i].replaceWithText(text);
        watchedMod_[i] = watchedFiles_[i].getLastModificationTime();
        watchedSize_[i] = watchedFiles_[i].getSize();
    }
}

void SceneWebUiEditorPanel::toggleEditOutside()
{
    if (watchingExternal_) {
        watchingExternal_ = false;
        stopTimer();
        filesSyncBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1f2733u));
        filesSyncBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffe6edf3u));
        filesSyncBtn_.setButtonText("Files & IDE v");
        statusLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff94a3b8u));
        statusLbl_.setText("External WebView2 sync stopped", juce::dontSendNotification);
        return;
    }

    std::string patchName;
    { std::lock_guard<std::mutex> lock(processor_.modelMutex()); patchName = processor_.patchDocument().name(); }
    watchedDir_ = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("Plugit").getChildFile("webui_external").getChildFile(sanitizeSlug(patchName));
    watchedDir_.createDirectory();

    juce::CodeDocument* docs[3] = {&htmlDoc_, &cssDoc_, &jsDoc_};
    for (size_t i = 0; i < 3; ++i) {
        watchedFiles_[i] = watchedDir_.getChildFile(kWebFileNames[i]);
        watchedFiles_[i].replaceWithText(docs[i]->getAllContent());
        watchedMod_[i] = watchedFiles_[i].getLastModificationTime();
        watchedSize_[i] = watchedFiles_[i].getSize();
    }

    externalReloadCountdown_ = 0;
    watchingExternal_ = true;
    startTimerHz(4);
    filesSyncBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff103d52u));
    filesSyncBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(0xff22d3eeu));
    filesSyncBtn_.setButtonText("Watching v");
    statusLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff38bdf8u));
    statusLbl_.setText("Watching: " + watchedDir_.getFileName() + " (index.html / styles.css / app.js)", juce::dontSendNotification);

    StudioPreferences prefs;
    prefs.load();
    bool launched = false;
    if (!prefs.codeEditorPath.empty()) {
        const juce::File editorBin(prefs.codeEditorPath);
        if (editorBin.existsAsFile()) {
            juce::ChildProcess proc;
            launched = proc.start(juce::StringArray{editorBin.getFullPathName(), watchedDir_.getFullPathName()});
        }
    }
    if (!launched) watchedDir_.startAsProcess();
}

void SceneWebUiEditorPanel::pollExternalFiles()
{
    if (!watchingExternal_) return;
    bool changed = false;
    for (size_t i = 0; i < 3; ++i) {
        if (!watchedFiles_[i].existsAsFile()) continue;
        const auto mtime = watchedFiles_[i].getLastModificationTime();
        const int64_t sz = watchedFiles_[i].getSize();
        if (mtime != watchedMod_[i] || sz != watchedSize_[i]) {
            watchedMod_[i] = mtime;
            watchedSize_[i] = sz;
            changed = true;
        }
    }
    if (changed) { externalReloadCountdown_ = 1; return; }
    if (externalReloadCountdown_ <= 0 || --externalReloadCountdown_ > 0) return;

    juce::CodeDocument* docs[3] = {&htmlDoc_, &cssDoc_, &jsDoc_};
    juce::StringArray syncedNames;
    syncing_ = true;
    for (size_t i = 0; i < 3; ++i) {
        if (!watchedFiles_[i].existsAsFile()) continue;
        const juce::String diskText = watchedFiles_[i].loadFileAsString();
        if (diskText != docs[i]->getAllContent()) {
            docs[i]->replaceAllContent(diskText);
            syncedNames.add(kWebFileNames[i]);
        }
    }
    syncing_ = false;
    if (!syncedNames.isEmpty()) {
        useWebViewToggle_.setToggleState(true, juce::dontSendNotification);
        suppressingWatchedWrite_ = true;
        applyToScene();
        suppressingWatchedWrite_ = false;
        statusLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff38bdf8u));
        statusLbl_.setText("Synced: " + syncedNames.joinIntoString(", "), juce::dontSendNotification);
    }
}

void SceneWebUiEditorPanel::timerCallback() { pollExternalFiles(); }

} // namespace plugit::editor
