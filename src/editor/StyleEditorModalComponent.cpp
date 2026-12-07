#include "plugit/editor/StyleEditorModalComponent.h"
#include <algorithm>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace plugit::editor {

namespace {

std::string toHexStr(uint32_t c)
{
    std::ostringstream oss;
    oss << "#" << std::hex << std::uppercase << std::setw(6) << std::setfill('0') << (c & 0xFFFFFFu);
    return oss.str();
}

} // namespace

StyleEditorModalComponent::StyleEditorModalComponent(StudioPreferences& prefs, std::filesystem::path styleFolder)
    : prefs_(prefs)
    , styleFolder_(std::move(styleFolder))
{
    titleLbl_.setFont(juce::FontOptions(14.0f, juce::Font::bold));
    titleLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
    addAndMakeVisible(titleLbl_);

    folderLbl_.setFont(11.0f);
    folderLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    addAndMakeVisible(folderLbl_);

    darkStarterBtn_.onClick = [this]() { applyBuiltinStarter("dark_studio"); };
    warmStarterBtn_.onClick = [this]() { applyBuiltinStarter("warm_hardware"); };
    lightStarterBtn_.onClick = [this]() { applyBuiltinStarter("light_and_flat"); };
    addAndMakeVisible(darkStarterBtn_);
    addAndMakeVisible(warmStarterBtn_);
    addAndMakeVisible(lightStarterBtn_);

    auto initPair = [this](juce::Label& l, juce::TextEditor& e) {
        l.setFont(11.0f);
        l.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
        addAndMakeVisible(l);
        e.onTextChange = [this]() { refreshLinterStatus(); repaint(); };
        addAndMakeVisible(e);
    };
    initPair(bgLbl_, bgEdit_);
    initPair(platesLbl_, platesEdit_);
    initPair(textLbl_, textEdit_);
    initPair(lightLbl_, lightEdit_);
    initPair(knobsLbl_, knobsEdit_);

    fontLbl_.setFont(11.0f);
    fontLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    addAndMakeVisible(fontLbl_);
    fontCombo_.setEditableText(true);
    fontCombo_.addItem("Inter", 1);
    fontCombo_.addItem("JetBrains Mono", 2);
    fontCombo_.addItem("Space Grotesk", 3);
    fontCombo_.addItem("IBM Plex Sans", 4);
    fontCombo_.addItem("DM Sans", 5);
    addAndMakeVisible(fontCombo_);

    lookLbl_.setFont(11.0f);
    lookLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    addAndMakeVisible(lookLbl_);
    lookCombo_.addItem("Night", 1);
    lookCombo_.addItem("Day", 2);
    lookCombo_.addItem("Flat", 3);
    lookCombo_.addItem("Warm", 4);
    lookCombo_.addItem("Glass", 5);
    lookCombo_.addItem("software", 6);
    lookCombo_.addItem("vector", 7);
    lookCombo_.addItem("hardware", 8);
    addAndMakeVisible(lookCombo_);

    metersLbl_.setFont(11.0f);
    metersLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    addAndMakeVisible(metersLbl_);
    metersCombo_.addItem("bar", 1);
    metersCombo_.addItem("needle_vu", 2);
    metersCombo_.addItem("seg_led", 3);
    addAndMakeVisible(metersCombo_);

    woodToggle_.setColour(juce::ToggleButton::textColourId, theme::live(ThemeToken::InterfaceText));
    addAndMakeVisible(woodToggle_);

    rulesHdrLbl_.setFont(juce::FontOptions(11.5f, juce::Font::bold));
    rulesHdrLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::InterfaceText));
    addAndMakeVisible(rulesHdrLbl_);

    charMeterLbl_.setFont(10.5f);
    charMeterLbl_.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(charMeterLbl_);

    rulesEdit_.setMultiLine(true);
    rulesEdit_.setReturnKeyStartsNewLine(true);
    rulesEdit_.onTextChange = [this]() { refreshLinterStatus(); };
    addAndMakeVisible(rulesEdit_);

    refsTelemetryLbl_.setFont(11.0f);
    refsTelemetryLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    addAndMakeVisible(refsTelemetryLbl_);

    revealBtn_.onClick = [this]() {
        if (!styleFolder_.empty())
            juce::File(juce::String(styleFolder_.string())).revealToUser();
    };
    cancelBtn_.onClick = [this]() { if (onDismiss) onDismiss(); };
    saveBtn_.setColour(juce::TextButton::buttonColourId, theme::live(ThemeToken::MainAccent));
    saveBtn_.setColour(juce::TextButton::textColourOffId, theme::live(ThemeToken::TextOnAccent));
    saveBtn_.onClick = [this]() { saveToDiskAndReload(); };

    addAndMakeVisible(revealBtn_);
    addAndMakeVisible(cancelBtn_);
    addAndMakeVisible(saveBtn_);

    if (styleFolder_.empty())
        styleFolder_ = std::filesystem::path(StudioPreferences::libraryRootDir().getChildFile("Styles").getChildFile("CustomStyle").getFullPathName().toStdString());

    const auto loaded = ReferenceImageDecoder::loadStyleFolderWithJuceImages(styleFolder_);
    loadFromProfile(loaded);
}

void StyleEditorModalComponent::loadFromProfile(const model::StyleProfile& prof)
{
    profile_ = prof;
    folderLbl_.setText("Folder: " + juce::String(styleFolder_.string()), juce::dontSendNotification);
    bgEdit_.setText(toHexStr(prof.backgroundColor), juce::dontSendNotification);
    platesEdit_.setText(toHexStr(prof.platesColor), juce::dontSendNotification);
    textEdit_.setText(toHexStr(prof.textColor), juce::dontSendNotification);
    lightEdit_.setText(toHexStr(prof.lightColor), juce::dontSendNotification);
    knobsEdit_.setText(
        (prof.knobStyle.empty() || prof.knobStyle == "standard")
            ? juce::String(toHexStr(prof.knobsColor))
            : juce::String(prof.knobStyle + " " + toHexStr(prof.knobsColor)),
        juce::dontSendNotification);
    fontCombo_.setText(prof.fontName.empty() ? "Inter" : prof.fontName, juce::dontSendNotification);
    int lookId = 1;
    if (prof.lookMode == "Day") lookId = 2;
    else if (prof.lookMode == "Flat") lookId = 3;
    else if (prof.lookMode == "Warm") lookId = 4;
    else if (prof.lookMode == "Glass") lookId = 5;
    else if (prof.lookMode == "software") lookId = 6;
    else if (prof.lookMode == "vector") lookId = 7;
    else if (prof.lookMode == "hardware") lookId = 8;
    lookCombo_.setSelectedId(lookId, juce::dontSendNotification);
    int meterId = 1;
    if (prof.meterStyle == "needle_vu") meterId = 2;
    else if (prof.meterStyle == "seg_led") meterId = 3;
    metersCombo_.setSelectedId(meterId, juce::dontSendNotification);
    woodToggle_.setToggleState(prof.hasWoodCheeks, juce::dontSendNotification);
    rulesEdit_.setText(prof.rulesText, juce::dontSendNotification);

    const auto& ra = prof.referenceAnalysis;
    refsTelemetryLbl_.setText(
        "references/: " + juce::String(ra.imagesAnalyzed) + "/4 images | Density "
        + juce::String(ra.visualDensity, 2) + " | Sheen " + juce::String(ra.materialMetallicity, 2),
        juce::dontSendNotification);
    refreshLinterStatus();
    repaint();
}

void StyleEditorModalComponent::applyBuiltinStarter(std::string_view exampleId)
{
    for (const auto& ex : model::StyleProfileParser::builtInExamples()) {
        if (ex.id == exampleId) {
            auto parsed = model::StyleProfileParser::parseStyleMarkdown(ex.styleMarkdownContent, styleFolder_);
            parsed.folderExists = true;
            parsed.referenceAnalysis = profile_.referenceAnalysis;
            loadFromProfile(parsed);
            return;
        }
    }
}

bool StyleEditorModalComponent::hasYamlFenceWarning() const noexcept
{
    const auto txt = rulesEdit_.getText().trimStart();
    return txt.startsWith("---");
}

void StyleEditorModalComponent::refreshLinterStatus()
{
    const size_t n = currentRulesCharCount();
    const bool over = (n > model::StyleProfile::kMaxRulesChars);
    const bool yamlWarn = hasYamlFenceWarning();
    charMeterLbl_.setColour(juce::Label::textColourId,
                            (over || yamlWarn) ? juce::Colour(0xfff59e0bu) : theme::live(ThemeToken::WireCv));
    charMeterLbl_.setText(
        (yamlWarn ? "YAML '---' fence disallowed!  |  " : "") + juce::String(n) + " / 6000 chars",
        juce::dontSendNotification);
}

std::string StyleEditorModalComponent::buildStyleMarkdownText() const
{
    std::ostringstream oss;
    oss << "background: " << bgEdit_.getText().trim().toStdString() << "\n"
        << "plates: " << platesEdit_.getText().trim().toStdString() << "\n"
        << "text: " << textEdit_.getText().trim().toStdString() << "\n"
        << "light: " << lightEdit_.getText().trim().toStdString() << "\n"
        << "knobs: " << (knobsEdit_.getText().trim().isEmpty() ? "#38BDF8" : knobsEdit_.getText().trim().toStdString()) << "\n";
    const std::string meterStr = metersCombo_.getText().trim().toStdString();
    if (!meterStr.empty() && meterStr != "bar")
        oss << "meters: " << meterStr << "\n";
    if (woodToggle_.getToggleState())
        oss << "wood: walnut\n";
    const std::string fontStr = fontCombo_.getText().trim().toStdString();
    oss << "font: " << (fontStr.empty() ? "Inter" : fontStr) << "\n"
        << "look: " << lookCombo_.getText().toStdString() << "\n\n"
        << rulesEdit_.getText().toStdString() << "\n";
    return oss.str();
}

bool StyleEditorModalComponent::saveToDiskAndReload()
{
    std::error_code ec;
    std::filesystem::create_directories(styleFolder_, ec);
    std::filesystem::create_directories(styleFolder_ / "references", ec);
    const auto mdPath = styleFolder_ / "style.md";
    std::ofstream ofs(mdPath, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open())
        return false;
    ofs << buildStyleMarkdownText();
    ofs.close();

    prefs_.assistStyleFolder = styleFolder_.string();
    prefs_.assistStyleEnabled = true;
    prefs_.save();

    profile_ = ReferenceImageDecoder::loadStyleFolderWithJuceImages(styleFolder_);
    loadFromProfile(profile_);
    if (onSaved)
        onSaved(profile_);
    return true;
}

void StyleEditorModalComponent::paint(juce::Graphics& g)
{
    g.fillAll(theme::live(ThemeToken::Chrome).withAlpha(0.80f));
    const auto card = getLocalBounds().reduced(std::max(24, getWidth() / 10), std::max(24, getHeight() / 10)).toFloat();
    g.setColour(theme::live(ThemeToken::Surfaces));
    g.fillRoundedRectangle(card, 12.0f);
    g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.75f));
    g.drawRoundedRectangle(card, 12.0f, 1.5f);

    // Draw reference K-Means palette swatch dots along footer
    float sx = card.getX() + 18.0f;
    const float sy = card.getBottom() - 68.0f;
    for (uint32_t col : profile_.referenceAnalysis.dominantColorsArgb) {
        g.setColour(juce::Colour(col));
        g.fillRoundedRectangle(sx, sy, 22.0f, 14.0f, 3.0f);
        g.setColour(theme::live(ThemeToken::Borders));
        g.drawRoundedRectangle(sx, sy, 22.0f, 14.0f, 3.0f, 0.8f);
        sx += 28.0f;
    }
}

void StyleEditorModalComponent::resized()
{
    auto card = getLocalBounds().reduced(std::max(24, getWidth() / 10), std::max(24, getHeight() / 10)).reduced(16);
    titleLbl_.setBounds(card.removeFromTop(24));
    folderLbl_.setBounds(card.removeFromTop(18));
    card.removeFromTop(6);

    auto starters = card.removeFromTop(24);
    darkStarterBtn_.setBounds(starters.removeFromLeft(102));
    starters.removeFromLeft(6);
    warmStarterBtn_.setBounds(starters.removeFromLeft(116));
    starters.removeFromLeft(6);
    lightStarterBtn_.setBounds(starters.removeFromLeft(112));
    card.removeFromTop(10);

    // 2 columns of header key:value controls
    const int hw = (card.getWidth() - 16) / 2;
    auto placeKv = [](juce::Rectangle<int> row, juce::Label& l, juce::Component& c) {
        l.setBounds(row.removeFromLeft(88));
        c.setBounds(row);
    };
    auto r1 = card.removeFromTop(24);
    placeKv(r1.removeFromLeft(hw), bgLbl_, bgEdit_); r1.removeFromLeft(16);
    placeKv(r1, platesLbl_, platesEdit_);
    card.removeFromTop(6);

    auto r2 = card.removeFromTop(24);
    placeKv(r2.removeFromLeft(hw), textLbl_, textEdit_); r2.removeFromLeft(16);
    placeKv(r2, lightLbl_, lightEdit_);
    card.removeFromTop(6);

    auto r3 = card.removeFromTop(24);
    placeKv(r3.removeFromLeft(hw), knobsLbl_, knobsEdit_); r3.removeFromLeft(16);
    placeKv(r3, fontLbl_, fontCombo_);
    card.removeFromTop(6);

    auto r4 = card.removeFromTop(24);
    placeKv(r4.removeFromLeft(hw), lookLbl_, lookCombo_); r4.removeFromLeft(16);
    placeKv(r4, metersLbl_, metersCombo_);
    card.removeFromTop(6);

    auto r5 = card.removeFromTop(24);
    woodToggle_.setBounds(r5.removeFromLeft(150));
    card.removeFromTop(8);

    auto footer = card.removeFromBottom(30);
    revealBtn_.setBounds(footer.removeFromLeft(112));
    saveBtn_.setBounds(footer.removeFromRight(170));
    footer.removeFromRight(8);
    cancelBtn_.setBounds(footer.removeFromRight(76));
    card.removeFromBottom(6);
    refsTelemetryLbl_.setBounds(card.removeFromBottom(20));
    card.removeFromBottom(22); // space for swatch chips

    auto rulesHdr = card.removeFromTop(20);
    charMeterLbl_.setBounds(rulesHdr.removeFromRight(220));
    rulesHdrLbl_.setBounds(rulesHdr);
    card.removeFromTop(4);
    rulesEdit_.setBounds(card);
}

} // namespace plugit::editor
