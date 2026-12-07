#include "plugit/editor/LabDrawerComponent.h"
#include "plugit/editor/StudioAccessibility.h"
#include <algorithm>
#include <cstdlib>

namespace plugit::editor {

namespace {

int voicesChoiceToComboIndex(model::LabVoicesChoice v) noexcept
{
    switch (v) {
    case model::LabVoicesChoice::V2:  return 1;
    case model::LabVoicesChoice::V4:  return 2;
    case model::LabVoicesChoice::V8:  return 3;
    case model::LabVoicesChoice::V16: return 4;
    default:                          return 0;
    }
}

model::LabVoicesChoice comboIndexToVoicesChoice(int idx) noexcept
{
    switch (idx) {
    case 1:  return model::LabVoicesChoice::V2;
    case 2:  return model::LabVoicesChoice::V4;
    case 3:  return model::LabVoicesChoice::V8;
    case 4:  return model::LabVoicesChoice::V16;
    default: return model::LabVoicesChoice::Auto;
    }
}

} // namespace

LabDrawerComponent::LabDrawerComponent(runtime::PlugitAudioProcessor& processor, StudioPreferences& prefs)
    : processor_(processor)
    , prefs_(prefs)
{
    mode_ = (prefs_.labMode == 1) ? model::LabMode::FxChain : model::LabMode::Instrument;
    voicing_ = static_cast<model::LabVoicing>(std::clamp(prefs_.labVoicing, 0, 2));
    if (prefs_.labVoices == 2) voices_ = model::LabVoicesChoice::V2;
    else if (prefs_.labVoices == 4) voices_ = model::LabVoicesChoice::V4;
    else if (prefs_.labVoices == 8) voices_ = model::LabVoicesChoice::V8;
    else if (prefs_.labVoices == 16) voices_ = model::LabVoicesChoice::V16;
    else voices_ = model::LabVoicesChoice::Auto;
    glide_ = static_cast<model::LabGlideChoice>(std::clamp(prefs_.labGlide, 0, 2));
    source_ = static_cast<model::LabSourceType>(std::clamp(prefs_.labSource, 0, 8));
    selectedInstrTags_ = prefs_.labInstrumentFlavourTags;
    selectedFxTags_ = prefs_.labFxTags;
    wrapFxInSubgraph_ = prefs_.labWrapFxInSubgraph;
    panelTheme_ = (prefs_.labPanelTheme == 1) ? model::LabPanelTheme::Day : model::LabPanelTheme::Night;

    titleLbl_.setFont(juce::FontOptions(13.0f, juce::Font::bold));
    titleLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::InterfaceText));
    titleLbl_.setMinimumHorizontalScale(0.75f);
    addAndMakeVisible(titleLbl_);

    subtitleLbl_.setFont(juce::FontOptions(9.5f, juce::Font::bold));
    subtitleLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
    addAndMakeVisible(subtitleLbl_);

    patchTypeLbl_.setFont(11.0f);
    patchTypeLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    addAndMakeVisible(patchTypeLbl_);

    patchTypeCombo_.addItemList({"Instrument", "FX Chain"}, 1);
    patchTypeCombo_.setSelectedId(mode_ == model::LabMode::FxChain ? 2 : 1, juce::dontSendNotification);
    patchTypeCombo_.onChange = [this]() {
        setLabMode(patchTypeCombo_.getSelectedId() == 2 ? model::LabMode::FxChain : model::LabMode::Instrument);
    };
    addAndMakeVisible(patchTypeCombo_);

    initCardsViewport();

    auto initHdr = [&](juce::TextButton& hdr, bool& flag) {
        hdr.setClickingTogglesState(false);
        hdr.getProperties().set("labAccordion", true);
        hdr.getProperties().set("labExpanded", flag);
        hdr.onClick = [this, &hdr, &flag]() {
            flag = !flag;
            hdr.getProperties().set("labExpanded", flag);
            resized();
            repaint();
        };
        addCardChild(hdr);
    };
    initHdr(cardRecipeHdr_, recipeExpanded_);
    initHdr(cardBuildHdr_, buildExpanded_);
    initHdr(cardPanelHdr_, panelExpanded_);

    auto initLbl = [&](juce::Label& l) {
        l.setFont(11.0f);
        l.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
        addCardChild(l);
    };
    initLbl(presetLbl_); initLbl(voicingLbl_); initLbl(voicesLbl_); initLbl(glideLbl_); initLbl(sourceLbl_);
    initLbl(tagsLbl_); initLbl(complexityLbl_); initLbl(seedLbl_); initLbl(creativityLbl_); initLbl(panelThemeLbl_);

    auto initValLbl = [&](juce::Label& l, int val) {
        l.setFont(juce::FontOptions(11.0f, juce::Font::bold));
        l.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
        l.setJustificationType(juce::Justification::centredRight);
        l.setText(juce::String(val) + "%", juce::dontSendNotification);
        addCardChild(l);
    };
    initValLbl(complexityValLbl_, mode_ == model::LabMode::Instrument ? prefs_.labInstrumentComplexity : prefs_.labFxComplexity);
    initValLbl(creativityValLbl_, prefs_.labCreativity);

    presetCombo_.addItem("Custom Recipe", 1);
    const auto& labPresets = model::LabGenerator::builtInPresets();
    for (size_t i = 0; i < labPresets.size(); ++i)
        presetCombo_.addItem("[" + labPresets[i].category + "] " + labPresets[i].name, static_cast<int>(i) + 2);
    presetCombo_.setSelectedId(1, juce::dontSendNotification);
    presetCombo_.onChange = [this]() {
        const int sid = presetCombo_.getSelectedId();
        const auto& all = model::LabGenerator::builtInPresets();
        if (sid >= 2 && static_cast<size_t>(sid - 2) < all.size())
            applyPresetById(all[static_cast<size_t>(sid - 2)].id);
    };
    addCardChild(presetCombo_);

    voicingCombo_.addItemList({"Auto", "Poly", "Mono"}, 1);
    voicingCombo_.setSelectedId(static_cast<int>(voicing_) + 1, juce::dontSendNotification);
    voicingCombo_.onChange = [this]() {
        setVoicing(static_cast<model::LabVoicing>(std::clamp(voicingCombo_.getSelectedId() - 1, 0, 2)));
    };
    addCardChild(voicingCombo_);

    voicesCombo_.addItemList({"Auto", "2 Voices", "4 Voices", "8 Voices", "16 Voices"}, 1);
    voicesCombo_.setSelectedId(voicesChoiceToComboIndex(voices_) + 1, juce::dontSendNotification);
    voicesCombo_.onChange = [this]() {
        voices_ = comboIndexToVoicesChoice(voicesCombo_.getSelectedId() - 1);
        syncControlsFromState();
        applyRecipeToPrefs();
    };
    addCardChild(voicesCombo_);

    glideCombo_.addItemList({"Auto", "Off", "On"}, 1);
    glideCombo_.setSelectedId(static_cast<int>(glide_) + 1, juce::dontSendNotification);
    glideCombo_.onChange = [this]() {
        glide_ = static_cast<model::LabGlideChoice>(std::clamp(glideCombo_.getSelectedId() - 1, 0, 2));
        syncControlsFromState();
        applyRecipeToPrefs();
    };
    addCardChild(glideCombo_);

    sourceCombo_.addItemList({"Auto", "Subtractive", "Supersaw", "Wavetable", "FM", "Additive", "Pluck", "West Coast", "Formant"}, 1);
    sourceCombo_.setSelectedId(static_cast<int>(source_) + 1, juce::dontSendNotification);
    sourceCombo_.onChange = [this]() {
        source_ = static_cast<model::LabSourceType>(std::clamp(sourceCombo_.getSelectedId() - 1, 0, 8));
        applyRecipeToPrefs();
    };
    addCardChild(sourceCombo_);

    auto wireTagList = [&](const std::vector<std::string>& items, std::vector<std::string>& sel,
                           std::vector<std::unique_ptr<juce::TextButton>>& dst) {
        for (const auto& t : items) {
            auto b = std::make_unique<juce::TextButton>(t);
            b->setClickingTogglesState(true);
            b->setToggleState(std::find(sel.begin(), sel.end(), t) != sel.end(), juce::dontSendNotification);
            b->onClick = [this, t, &sel, ptr = b.get()]() {
                const bool on = ptr->getToggleState();
                sel.erase(std::remove(sel.begin(), sel.end(), t), sel.end());
                if (on) sel.push_back(t);
                styleSegmentedRow();
                applyRecipeToPrefs();
            };
            addCardChild(*b);
            dst.push_back(std::move(b));
        }
    };
    wireTagList(model::LabGenerator::availableInstrumentFlavours(), selectedInstrTags_, instrTagButtons_);
    wireTagList(model::LabGenerator::availableFxTags(), selectedFxTags_, fxTagButtons_);

    complexitySlider_.setRange(1.0, 100.0, 1.0);
    complexitySlider_.setValue(mode_ == model::LabMode::Instrument ? prefs_.labInstrumentComplexity : prefs_.labFxComplexity, juce::dontSendNotification);
    complexitySlider_.setSliderStyle(juce::Slider::LinearHorizontal);
    complexitySlider_.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
    complexitySlider_.onValueChange = [this]() {
        complexityValLbl_.setText(juce::String(static_cast<int>(complexitySlider_.getValue())) + "%", juce::dontSendNotification);
        applyRecipeToPrefs();
    };
    addCardChild(complexitySlider_);

    auto initRingToggle = [&](juce::ToggleButton& tb, bool state, std::function<void()> cb) {
        tb.setLookAndFeel(labLnf_.get());
        tb.setToggleState(state, juce::dontSendNotification);
        tb.onClick = std::move(cb);
        addCardChild(tb);
    };
    initRingToggle(createNewToggle_, createNewPatch_, [this]() { setCreateNewPatch(createNewToggle_.getToggleState()); });
    initRingToggle(wrapFxToggle_, wrapFxInSubgraph_, [this]() {
        wrapFxInSubgraph_ = wrapFxToggle_.getToggleState();
        refreshDestinationCaption(activeContainerDoc_, activeContainerId_, selectedNodeId_);
        applyRecipeToPrefs();
    });
    initRingToggle(replaceSubToggle_, replaceSelectedSubgraph_, [this]() { setReplaceSelectedSubgraph(replaceSubToggle_.getToggleState()); });
    initRingToggle(generatePanelToggle_, generateFrontPanel_, [this]() {
        generateFrontPanel_ = generatePanelToggle_.getToggleState();
    });

    seedEdit_.setTextToShowWhenEmpty("Auto", theme::live(ThemeToken::SecondaryText).withAlpha(0.55f));
    seedEdit_.onTextChange = [this]() {
        const auto s = seedEdit_.getText().trim();
        seedValue_ = s.isEmpty() ? 0u : static_cast<uint32_t>(std::max(0, s.getIntValue()));
    };
    addCardChild(seedEdit_);

    diceBtn_.setTooltip("Roll new random seed");
    diceBtn_.onClick = [this]() {
        seedValue_ = static_cast<uint32_t>(juce::Random::getSystemRandom().nextInt(999999) + 1);
        seedEdit_.setText(juce::String(seedValue_), juce::dontSendNotification);
    };
    addCardChild(diceBtn_);

    varyBtn_.setTooltip("Create controlled ±15% seed & character variation (keeps A/B backup)");
    varyBtn_.onClick = [this]() { triggerVariation(); };
    addCardChild(varyBtn_);

    abSeedBtn_.setTooltip("A/B toggle between previous and varied seed/recipe");
    abSeedBtn_.setEnabled(false);
    abSeedBtn_.onClick = [this]() { toggleAbSeed(); };
    addCardChild(abSeedBtn_);

    sanityBadgeLbl_.setFont(10.5f);
    sanityBadgeLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::WireCv));
    sanityBadgeLbl_.setText("Acoustic Sanity Gate: Armed (256-spl check)", juce::dontSendNotification);
    addCardChild(sanityBadgeLbl_);

    creativitySlider_.setRange(1.0, 100.0, 1.0);
    creativitySlider_.setValue(prefs_.labCreativity, juce::dontSendNotification);
    creativitySlider_.setSliderStyle(juce::Slider::LinearHorizontal);
    creativitySlider_.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
    creativitySlider_.onValueChange = [this]() {
        creativityValLbl_.setText(juce::String(static_cast<int>(creativitySlider_.getValue())) + "%", juce::dontSendNotification);
        applyRecipeToPrefs();
    };
    addCardChild(creativitySlider_);

    themeCombo_.addItemList({"Night", "Day"}, 1);
    themeCombo_.setSelectedId(panelTheme_ == model::LabPanelTheme::Day ? 2 : 1, juce::dontSendNotification);
    themeCombo_.onChange = [this]() {
        panelTheme_ = (themeCombo_.getSelectedId() == 2) ? model::LabPanelTheme::Day : model::LabPanelTheme::Night;
        syncControlsFromState();
        applyRecipeToPrefs();
    };
    addCardChild(themeCombo_);

    regenPanelBtn_.onClick = [this]() { triggerRegeneratePanel(); };
    addCardChild(regenPanelBtn_);

    targetCaptionLbl_.setFont(10.5f);
    targetCaptionLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    targetCaptionLbl_.setJustificationType(juce::Justification::centred);
    targetCaptionLbl_.setMinimumHorizontalScale(0.70f);
    addAndMakeVisible(targetCaptionLbl_);

    generateBtn_.setColour(juce::TextButton::buttonColourId, theme::live(ThemeToken::MainAccent));
    generateBtn_.setColour(juce::TextButton::textColourOffId, theme::live(ThemeToken::TextOnAccent));
    generateBtn_.onClick = [this]() { triggerGenerate(); };
    addAndMakeVisible(generateBtn_);

    complexitySlider_.setLookAndFeel(labLnf_.get());
    creativitySlider_.setLookAndFeel(labLnf_.get());
    cardRecipeHdr_.setLookAndFeel(labLnf_.get());
    cardBuildHdr_.setLookAndFeel(labLnf_.get());
    cardPanelHdr_.setLookAndFeel(labLnf_.get());

    StudioAccessibility::configureCombo(patchTypeCombo_, "Lab Patch Type");
    StudioAccessibility::configureCombo(presetCombo_, "Lab Recipe Preset");
    StudioAccessibility::configureCombo(voicingCombo_, "Voicing Mode");
    StudioAccessibility::configureCombo(voicesCombo_, "Polyphony Voices");
    StudioAccessibility::configureCombo(glideCombo_, "Pitch Glide Mode");
    StudioAccessibility::configureCombo(sourceCombo_, "Oscillator Source Engine");
    StudioAccessibility::configureCombo(themeCombo_, "Front Panel Theme");
    StudioAccessibility::configureSlider(complexitySlider_, "Graph Complexity", "%");
    StudioAccessibility::configureSlider(creativitySlider_, "Harmonic & Modulation Creativity", "%");
    StudioAccessibility::configureControlMetadata(seedEdit_, "Deterministic Seed", "Numeric seed for repeatable Lab synthesis", true);
    StudioAccessibility::configureButton(diceBtn_, "Random Seed", "Roll a new deterministic random seed");
    StudioAccessibility::configureButton(varyBtn_, "Seed Variation", "Create a +-15% seed and character variation");
    StudioAccessibility::configureButton(abSeedBtn_, "A/B Seed Compare", "Toggle between current and previous recipe seed");
    StudioAccessibility::configureButton(regenPanelBtn_, "Regenerate Front Panel", "Rebuild Front Panel layout cleanly");
    StudioAccessibility::configureButton(generateBtn_, "Generate Lab Patch", "Synthesize full Instrument or FX patch");

    syncControlsFromState();
}

LabDrawerComponent::~LabDrawerComponent()
{
    complexitySlider_.setLookAndFeel(nullptr);
    creativitySlider_.setLookAndFeel(nullptr);
    createNewToggle_.setLookAndFeel(nullptr);
    wrapFxToggle_.setLookAndFeel(nullptr);
    replaceSubToggle_.setLookAndFeel(nullptr);
    generatePanelToggle_.setLookAndFeel(nullptr);
    cardRecipeHdr_.setLookAndFeel(nullptr);
    cardBuildHdr_.setLookAndFeel(nullptr);
    cardPanelHdr_.setLookAndFeel(nullptr);
}

void LabDrawerComponent::applyPresetById(std::string_view presetIdOrName)
{
    model::LabRecipePresetInfo p;
    if (!model::LabGenerator::tryFindPreset(presetIdOrName, p))
        return;
    mode_ = p.recipe.mode;
    voicing_ = p.recipe.voicing;
    voices_ = p.recipe.voices;
    glide_ = p.recipe.glide;
    source_ = p.recipe.source;
    selectedInstrTags_ = p.recipe.instrumentFlavourTags;
    selectedFxTags_ = p.recipe.fxTags;
    wrapFxInSubgraph_ = p.recipe.wrapFxInSubgraph;
    generateFrontPanel_ = p.recipe.generateFrontPanel;
    panelTheme_ = p.recipe.panelTheme;
    seedValue_ = p.recipe.seed;

    patchTypeCombo_.setSelectedId(mode_ == model::LabMode::FxChain ? 2 : 1, juce::dontSendNotification);
    voicingCombo_.setSelectedId(static_cast<int>(voicing_) + 1, juce::dontSendNotification);
    voicesCombo_.setSelectedId(voicesChoiceToComboIndex(voices_) + 1, juce::dontSendNotification);
    glideCombo_.setSelectedId(static_cast<int>(glide_) + 1, juce::dontSendNotification);
    sourceCombo_.setSelectedId(static_cast<int>(source_) + 1, juce::dontSendNotification);
    themeCombo_.setSelectedId(panelTheme_ == model::LabPanelTheme::Day ? 2 : 1, juce::dontSendNotification);
    wrapFxToggle_.setToggleState(wrapFxInSubgraph_, juce::dontSendNotification);
    generatePanelToggle_.setToggleState(generateFrontPanel_, juce::dontSendNotification);
    const int comp = mode_ == model::LabMode::Instrument ? p.recipe.instrumentComplexity : p.recipe.fxComplexity;
    complexitySlider_.setValue(comp, juce::dontSendNotification);
    complexityValLbl_.setText(juce::String(comp) + "%", juce::dontSendNotification);
    creativitySlider_.setValue(p.recipe.creativity, juce::dontSendNotification);
    creativityValLbl_.setText(juce::String(p.recipe.creativity) + "%", juce::dontSendNotification);
    seedEdit_.setText(seedValue_ > 0 ? juce::String(seedValue_) : juce::String(), juce::dontSendNotification);
    tagsLbl_.setText(mode_ == model::LabMode::Instrument ? "Flavour Tags" : "FX Chain Tags", juce::dontSendNotification);

    for (auto& b : instrTagButtons_) {
        const std::string t = b->getButtonText().toStdString();
        b->setToggleState(std::find(selectedInstrTags_.begin(), selectedInstrTags_.end(), t) != selectedInstrTags_.end(), juce::dontSendNotification);
    }
    for (auto& b : fxTagButtons_) {
        const std::string t = b->getButtonText().toStdString();
        b->setToggleState(std::find(selectedFxTags_.begin(), selectedFxTags_.end(), t) != selectedFxTags_.end(), juce::dontSendNotification);
    }
    syncControlsFromState();
    applyRecipeToPrefs();
    resized();
}

void LabDrawerComponent::setLabMode(model::LabMode mode)
{
    if (mode_ == mode) return;
    applyRecipeToPrefs();
    mode_ = mode;
    patchTypeCombo_.setSelectedId(mode_ == model::LabMode::FxChain ? 2 : 1, juce::dontSendNotification);
    const int comp = mode_ == model::LabMode::Instrument ? prefs_.labInstrumentComplexity : prefs_.labFxComplexity;
    complexitySlider_.setValue(comp, juce::dontSendNotification);
    complexityValLbl_.setText(juce::String(comp) + "%", juce::dontSendNotification);
    tagsLbl_.setText(mode_ == model::LabMode::Instrument ? "Flavour Tags" : "FX Chain Tags", juce::dontSendNotification);
    syncControlsFromState();
    resized();
}

void LabDrawerComponent::setVoicing(model::LabVoicing v)
{
    voicing_ = v;
    voicingCombo_.setSelectedId(static_cast<int>(v) + 1, juce::dontSendNotification);
    syncControlsFromState();
    applyRecipeToPrefs();
}

void LabDrawerComponent::setCreateNewPatch(bool v)
{
    createNewPatch_ = v;
    if (createNewPatch_) replaceSelectedSubgraph_ = false;
    createNewToggle_.setToggleState(createNewPatch_, juce::dontSendNotification);
    replaceSubToggle_.setToggleState(replaceSelectedSubgraph_, juce::dontSendNotification);
    refreshDestinationCaption(activeContainerDoc_, activeContainerId_, selectedNodeId_);
}

void LabDrawerComponent::setReplaceSelectedSubgraph(bool v)
{
    replaceSelectedSubgraph_ = v;
    if (replaceSelectedSubgraph_) createNewPatch_ = false;
    createNewToggle_.setToggleState(createNewPatch_, juce::dontSendNotification);
    replaceSubToggle_.setToggleState(replaceSelectedSubgraph_, juce::dontSendNotification);
    refreshDestinationCaption(activeContainerDoc_, activeContainerId_, selectedNodeId_);
}

void LabDrawerComponent::styleSegmentedRow()
{
    const bool voicesEn = (voicing_ != model::LabVoicing::Mono);
    voicesCombo_.setEnabled(voicesEn);
    voicesCombo_.setAlpha(voicesEn ? 1.0f : 0.38f);
    voicesLbl_.setAlpha(voicesEn ? 1.0f : 0.45f);

    auto styleChip = [&](juce::TextButton& b, bool on, bool enabled = true) {
        b.setEnabled(enabled);
        b.setAlpha(enabled ? 1.0f : 0.36f);
        b.setColour(juce::TextButton::buttonColourId,
                    on ? theme::live(ThemeToken::MainAccent).withAlpha(0.24f) : theme::live(ThemeToken::NodeBody));
        b.setColour(juce::TextButton::textColourOffId,
                    on ? theme::live(ThemeToken::MainAccent) : theme::live(ThemeToken::SecondaryText));
    };
    for (auto& b : instrTagButtons_) styleChip(*b, b->getToggleState());
    for (auto& b : fxTagButtons_) styleChip(*b, b->getToggleState());
    styleChip(varyBtn_, false, true);
    styleChip(abSeedBtn_, abShowingPrev_, hasPrevSeed_);
    styleChip(diceBtn_, false, true);
}

void LabDrawerComponent::syncControlsFromState()
{
    styleSegmentedRow();
    refreshDestinationCaption(activeContainerDoc_, activeContainerId_, selectedNodeId_);
}

void LabDrawerComponent::applyRecipeToPrefs() const
{
    prefs_.labMode = static_cast<int>(mode_);
    prefs_.labVoicing = static_cast<int>(voicing_);
    prefs_.labVoices = static_cast<int>(voices_);
    prefs_.labGlide = static_cast<int>(glide_);
    prefs_.labSource = static_cast<int>(source_);
    prefs_.labInstrumentFlavourTags = selectedInstrTags_;
    prefs_.labFxTags = selectedFxTags_;
    if (mode_ == model::LabMode::Instrument)
        prefs_.labInstrumentComplexity = static_cast<int>(complexitySlider_.getValue());
    else
        prefs_.labFxComplexity = static_cast<int>(complexitySlider_.getValue());
    prefs_.labCreativity = static_cast<int>(creativitySlider_.getValue());
    prefs_.labPanelTheme = (panelTheme_ == model::LabPanelTheme::Day) ? 1 : 0;
    prefs_.labWrapFxInSubgraph = wrapFxInSubgraph_;
    prefs_.save();
}

void LabDrawerComponent::refreshDestinationCaption(
    const model::PatchDocument* activeContainerDoc,
    uint64_t activeContainerNodeId,
    uint64_t selectedNodeId)
{
    activeContainerDoc_ = activeContainerDoc;
    activeContainerId_ = activeContainerNodeId;
    selectedNodeId_ = selectedNodeId;
    const auto r = currentRecipe();
    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    targetCaptionLbl_.setText(
        model::LabGenerator::describeTargetDestination(r, processor_.patchDocument(), activeContainerDoc_, activeContainerId_),
        juce::dontSendNotification);
}

} // namespace plugit::editor
