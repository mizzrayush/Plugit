#include "plugit/editor/ModuleAuthoringDialog.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include <algorithm>
#include <filesystem>

namespace plugit::editor {

ModuleAuthoringDialog::ModuleAuthoringDialog(
    runtime::PlugitAudioProcessor& processor,
    StudioPreferences& prefs,
    uint64_t targetNodeId)
    : processor_(processor)
    , prefs_(prefs)
    , targetNodeId_(targetNodeId)
{
    titleLbl_.setFont(juce::FontOptions(14.5f, juce::Font::bold));
    titleLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
    addAndMakeVisible(titleLbl_);

    auto setupField = [this](juce::Label& l, juce::TextEditor& e, const juce::String& init) {
        l.setFont(11.5f);
        l.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
        addAndMakeVisible(l);
        e.setText(init, juce::dontSendNotification);
        e.setColour(juce::TextEditor::backgroundColourId, theme::live(ThemeToken::Background));
        e.setColour(juce::TextEditor::textColourId, theme::live(ThemeToken::InterfaceText));
        e.setColour(juce::TextEditor::outlineColourId, theme::live(ThemeToken::Borders));
        addAndMakeVisible(e);
    };

    juce::String defName = "Custom Module";
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (targetNodeId_ != 0) {
            if (const auto* n = processor_.patchDocument().findNodeRecursive(targetNodeId_))
                defName = n->label;
        } else {
            defName = processor_.patchDocument().name();
        }
    }

    setupField(nameLbl_, nameEdit_, defName);
    setupField(authorLbl_, authorEdit_, "Plugit User");
    setupField(descLbl_, descEdit_, "Reusable modular DSP building block");

    categoryLbl_.setFont(11.5f);
    categoryLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    addAndMakeVisible(categoryLbl_);
    categoryCombo_.addItemList({"Synths", "Filters", "Effects", "Modulation", "Sequencers", "Utility", "Custom"}, 1);
    categoryCombo_.setSelectedId(7, juce::dontSendNotification);
    addAndMakeVisible(categoryCombo_);

    widthLbl_.setFont(11.5f);
    widthLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    addAndMakeVisible(widthLbl_);
    widthSlider_.setRange(4.0, 48.0, 2.0);
    widthSlider_.setValue(12.0, juce::dontSendNotification);
    widthSlider_.setSliderStyle(juce::Slider::LinearHorizontal);
    widthSlider_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 48, 20);
    addAndMakeVisible(widthSlider_);

    includePresetToggle_.setToggleState(true, juce::dontSendNotification);
    addAndMakeVisible(includePresetToggle_);

    statusLbl_.setFont(11.0f);
    statusLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    addAndMakeVisible(statusLbl_);

    saveBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff0e7490u));
    saveBtn_.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
    saveBtn_.onClick = [this]() { saveAuthoredModule(); };
    addAndMakeVisible(saveBtn_);

    cancelBtn_.onClick = [this]() { if (onDismiss) onDismiss(); };
    addAndMakeVisible(cancelBtn_);
}

void ModuleAuthoringDialog::saveAuthoredModule()
{
    const auto name = nameEdit_.getText().trim().toStdString();
    if (name.empty()) {
        statusLbl_.setText("Enter a module name.", juce::dontSendNotification);
        return;
    }

    std::string slug;
    for (char c : name) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')
            slug.push_back(c);
        else if (c == ' ')
            slug.push_back('_');
    }
    if (slug.empty()) slug = "custom_module";

    const auto modsDir = std::filesystem::path(prefs_.resolvedModulesDir().getFullPathName().toStdString()) / "User";
    std::error_code ec;
    std::filesystem::create_directories(modsDir, ec);
    const auto outPath = modsDir / (slug + ".plugmod");

    model::PackagedModuleEntry entry;
    entry.meta.id = "user." + slug;
    entry.meta.name = name;
    entry.meta.author = authorEdit_.getText().trim().toStdString();
    entry.meta.category = categoryCombo_.getText().toStdString();
    entry.meta.description = descEdit_.getText().trim().toStdString();
    entry.meta.itemKind = model::ModuleItemKind::Module;

    bool ok = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& doc = processor_.patchDocument();
        if (targetNodeId_ != 0) {
            if (const auto* n = doc.findNodeRecursive(targetNodeId_)) {
                entry = model::ModulePackager::captureNodeAsModule(*n, doc, entry.meta);
            }
        } else if (!doc.nodes().empty()) {
            entry = model::ModulePackager::captureNodeAsModule(doc.nodes().front(), doc, entry.meta);
        }
        if (entry.nodePayloadJson.is_null() || entry.nodePayloadJson.empty())
            entry.nodePayloadJson = doc.toJson();
        ok = model::ModulePackager::saveSingleModule(entry, outPath);
    }

    if (!ok) {
        statusLbl_.setText("Failed to write " + juce::String(outPath.string()), juce::dontSendNotification);
        return;
    }
    if (onModuleSaved) onModuleSaved(outPath);
    if (onDismiss) onDismiss();
}

void ModuleAuthoringDialog::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xc8060b10));
    const auto card = getLocalBounds().reduced(std::max(16, (getWidth() - 440) / 2),
                                                std::max(16, (getHeight() - 320) / 2)).toFloat();
    g.setColour(theme::live(ThemeToken::Surfaces));
    g.fillRoundedRectangle(card, 10.0f);
    g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.75f));
    g.drawRoundedRectangle(card, 10.0f, 1.4f);
}

void ModuleAuthoringDialog::resized()
{
    const auto card = getLocalBounds().reduced(std::max(16, (getWidth() - 440) / 2),
                                                std::max(16, (getHeight() - 320) / 2)).reduced(18, 14);
    auto a = card;
    titleLbl_.setBounds(a.removeFromTop(24));
    a.removeFromTop(8);

    auto row = [&](juce::Label& l, juce::Component& c, int h = 24) {
        auto r = a.removeFromTop(h);
        l.setBounds(r.removeFromLeft(84));
        r.removeFromLeft(6);
        c.setBounds(r);
        a.removeFromTop(8);
    };

    row(nameLbl_, nameEdit_);
    row(authorLbl_, authorEdit_);
    row(categoryLbl_, categoryCombo_);
    row(descLbl_, descEdit_, 36);
    row(widthLbl_, widthSlider_);
    includePresetToggle_.setBounds(a.removeFromTop(22));
    a.removeFromTop(6);

    auto footer = a.removeFromBottom(28);
    saveBtn_.setBounds(footer.removeFromRight(108));
    footer.removeFromRight(6);
    cancelBtn_.setBounds(footer.removeFromRight(76));
    statusLbl_.setBounds(footer);
}

} // namespace plugit::editor
