#include "plugit/editor/AssistDrawerComponent.h"

namespace plugit::editor {

bool AssistDrawerComponent::showsFolderNotFoundWarning() const noexcept
{
    return prefs_.assistStyleEnabled && !prefs_.assistStyleFolder.empty() && !loadedStyle_.folderExists;
}

void AssistDrawerComponent::reloadActiveStyleProfile()
{
    if (prefs_.assistStyleFolder.empty()) {
        loadedStyle_ = {};
        loadedStyle_.folderName = "Default Studio";
    } else {
        loadedStyle_ = ReferenceImageDecoder::loadStyleFolderWithJuceImages(
            std::filesystem::path(prefs_.assistStyleFolder));
    }
    updateStyleStatusUi();
}

void AssistDrawerComponent::updateStyleStatusUi()
{
    const bool on = prefs_.assistStyleEnabled;
    styleTogglePill_.setButtonText(on ? "Style: ON" : "Style: OFF");
    styleTogglePill_.setColour(juce::TextButton::buttonColourId,
                               on ? theme::live(ThemeToken::MainAccent).withAlpha(0.24f) : theme::live(ThemeToken::NodeBody));
    styleTogglePill_.setColour(juce::TextButton::textColourOffId,
                               on ? theme::live(ThemeToken::MainAccent) : theme::live(ThemeToken::SecondaryText));

    if (showsFolderNotFoundWarning()) {
        styleStatusLbl_.setColour(juce::Label::textColourId, juce::Colour(0xfff59e0bu));
        styleStatusLbl_.setText("folder not found: " + juce::String(loadedStyle_.folderName), juce::dontSendNotification);
    } else if (!prefs_.assistStyleFolder.empty() && loadedStyle_.folderExists) {
        styleStatusLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::WireCv));
        styleStatusLbl_.setText(juce::String(loadedStyle_.folderName), juce::dontSendNotification);
    } else {
        styleStatusLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
        styleStatusLbl_.setText("Default Studio", juce::dontSendNotification);
    }

    const size_t rc = loadedStyle_.rulesText.size();
    const size_t imgs = loadedStyle_.referenceAnalysis.imagesAnalyzed;
    rulesMeterLbl_.setText(
        "refs: " + juce::String(imgs) + "/4  |  rules: " + juce::String(rc) + "/6000",
        juce::dontSendNotification);
    rebuildSwatchChips();
    repaint();
}

void AssistDrawerComponent::showStyleFolderMenu()
{
    juce::PopupMenu m;
    m.addItem(8, "Edit style.md & references/...");
    m.addSeparator();
    m.addItem(1, "New style folder (Dark studio)...");
    m.addItem(2, "New style folder (Warm hardware)...");
    m.addItem(3, "New style folder (Light and flat)...");
    m.addSeparator();
    m.addItem(4, "Choose existing style folder...");
    m.addItem(5, "Reveal active style folder", !prefs_.assistStyleFolder.empty() && loadedStyle_.folderExists);
    m.addItem(6, "Reload style.md & references now");
    m.addItem(7, "Clear active style folder");

    juce::Component::SafePointer<AssistDrawerComponent> safeThis(this);
    m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&styleMenuBtn_), [safeThis](int r) {
        if (!safeThis) return;
        if (r == 8 && safeThis->onOpenStyleEditor)
            safeThis->onOpenStyleEditor(std::filesystem::path(safeThis->prefs_.assistStyleFolder));
        else if (r == 1) safeThis->openNewStyleFolderDialog("dark_studio");
        else if (r == 2) safeThis->openNewStyleFolderDialog("warm_hardware");
        else if (r == 3) safeThis->openNewStyleFolderDialog("light_and_flat");
        else if (r == 4) safeThis->openChooseStyleFolderDialog();
        else if (r == 5) juce::File(safeThis->prefs_.assistStyleFolder).revealToUser();
        else if (r == 6) safeThis->reloadActiveStyleProfile();
        else if (r == 7) {
            safeThis->prefs_.assistStyleFolder.clear();
            safeThis->prefs_.save();
            safeThis->reloadActiveStyleProfile();
        }
    });
}

void AssistDrawerComponent::openNewStyleFolderDialog(std::string_view exampleId)
{
    const auto base = StudioPreferences::libraryRootDir().getChildFile("Styles");
    base.createDirectory();
    fileChooser_ = std::make_unique<juce::FileChooser>("Create New AI Style Folder", base);
    const std::string exId(exampleId);
    juce::Component::SafePointer<AssistDrawerComponent> safeThis(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
        [safeThis, exId](const juce::FileChooser& fc) {
            if (!safeThis) return;
            const auto dir = fc.getResult();
            if (dir == juce::File{}) return;
            std::string err;
            if (model::StyleProfileParser::createStyleFolderWithExample(
                    std::filesystem::path(dir.getFullPathName().toStdString()), exId, &err)) {
                safeThis->prefs_.assistStyleFolder = dir.getFullPathName().toStdString();
                safeThis->prefs_.assistStyleEnabled = true;
                safeThis->prefs_.save();
                safeThis->reloadActiveStyleProfile();
            }
        });
}

void AssistDrawerComponent::openChooseStyleFolderDialog()
{
    fileChooser_ = std::make_unique<juce::FileChooser>("Choose AI Style Folder", StudioPreferences::libraryRootDir());
    juce::Component::SafePointer<AssistDrawerComponent> safeThis(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
        [safeThis](const juce::FileChooser& fc) {
            if (!safeThis) return;
            const auto dir = fc.getResult();
            if (!dir.isDirectory()) return;
            safeThis->prefs_.assistStyleFolder = dir.getFullPathName().toStdString();
            safeThis->prefs_.assistStyleEnabled = true;
            safeThis->prefs_.save();
            safeThis->reloadActiveStyleProfile();
        });
}

void AssistDrawerComponent::rebuildSwatchChips()
{
    swatchChips_.clear();
    std::vector<uint32_t> dots;
    if (loadedStyle_.referenceAnalysis.valid && !loadedStyle_.referenceAnalysis.dominantColorsArgb.empty()) {
        dots = loadedStyle_.referenceAnalysis.dominantColorsArgb;
    } else if (loadedStyle_.styleFileFound) {
        dots = {loadedStyle_.backgroundColor, loadedStyle_.platesColor, loadedStyle_.lightColor,
                loadedStyle_.knobsColor, loadedStyle_.textColor};
    } else {
        dots = {0xff10b981u, 0xff22d3eeu, 0xfff59e0bu, 0xffa78bfau, 0xff161b22u};
    }

    float sx = 10.0f;
    const float sy = 77.0f;
    const size_t n = std::min<size_t>(dots.size(), 6);
    swatchChips_.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        swatchChips_.push_back({juce::Rectangle<float>(sx, sy, 12.0f, 12.0f), dots[i]});
        sx += 16.0f;
    }
}

bool AssistDrawerComponent::clickSwatchAtIndex(size_t index, bool applyRestyleNow)
{
    if (swatchChips_.empty())
        rebuildSwatchChips();
    if (index >= swatchChips_.size())
        return false;

    const uint32_t col = swatchChips_[index].argb;
    const juce::String hex = "#" + juce::String::toHexString(static_cast<int>(col & 0xFFFFFFu)).paddedLeft('0', 6).toUpperCase();
    juce::SystemClipboard::copyTextToClipboard(hex);

    if (applyRestyleNow) {
        lastSwatchNote_ = "Restyled " + hex;
        setPromptText("Restyle this open project in " + hex);
        submitPrompt(false);
    } else {
        lastSwatchNote_ = "Copied " + hex;
        const juce::String cur = promptEdit_.getText().trim();
        if (cur.isEmpty())
            setPromptText("Build a synth with " + hex + " hardware panel accent");
        else if (!cur.contains(hex))
            setPromptText(cur + " with " + hex + " accent");
    }
    repaint();
    return true;
}

void AssistDrawerComponent::mouseDown(const juce::MouseEvent& e)
{
    const auto pt = e.position;
    for (size_t i = 0; i < swatchChips_.size(); ++i) {
        if (swatchChips_[i].bounds.expanded(3.0f).contains(pt)) {
            clickSwatchAtIndex(i, e.mods.isRightButtonDown() || e.mods.isPopupMenu());
            return;
        }
    }
    juce::Component::mouseDown(e);
}

} // namespace plugit::editor
