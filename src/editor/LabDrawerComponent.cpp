#include "plugit/editor/LabDrawerComponent.h"
#include "plugit/editor/StudioAccessibility.h"
#include <algorithm>

namespace plugit::editor {

namespace {

int voicesChoiceToComboIndex(model::LabVoicesChoice v) noexcept
{
    switch (v) {
    case model::LabVoicesChoice::V2:   return 1;
    case model::LabVoicesChoice::V4:   return 2;
    case model::LabVoicesChoice::V8:   return 3;
    case model::LabVoicesChoice::V16:  return 4;
    case model::LabVoicesChoice::V32:  return 5;
    case model::LabVoicesChoice::V64:  return 6;
    case model::LabVoicesChoice::V128: return 7;
    default:                           return 0;
    }
}

model::LabVoicesChoice comboIndexToVoicesChoice(int idx) noexcept
{
    switch (idx) {
    case 1:  return model::LabVoicesChoice::V2;
    case 2:  return model::LabVoicesChoice::V4;
    case 3:  return model::LabVoicesChoice::V8;
    case 4:  return model::LabVoicesChoice::V16;
    case 5:  return model::LabVoicesChoice::V32;
    case 6:  return model::LabVoicesChoice::V64;
    case 7:  return model::LabVoicesChoice::V128;
    default: return model::LabVoicesChoice::Auto;
    }
}

bool isFxLikeMode(model::LabMode m) noexcept
{
    return m == model::LabMode::FxChain || m == model::LabMode::Mastering;
}

} // namespace

LabDrawerComponent::LabDrawerComponent(runtime::PlugitAudioProcessor& processor, StudioPreferences& prefs)
    : processor_(processor)
    , prefs_(prefs)
{
    mode_ = static_cast<model::LabMode>(std::clamp(prefs_.labMode, 0, 6));
    architecture_ = static_cast<model::LabVoiceArchitecture>(std::clamp(prefs_.labArchitecture, 0, 6));
    voicing_ = static_cast<model::LabVoicing>(std::clamp(prefs_.labVoicing, 0, 2));
    if (prefs_.labVoices == 2) voices_ = model::LabVoicesChoice::V2;
    else if (prefs_.labVoices == 4) voices_ = model::LabVoicesChoice::V4;
    else if (prefs_.labVoices == 8) voices_ = model::LabVoicesChoice::V8;
    else if (prefs_.labVoices == 16) voices_ = model::LabVoicesChoice::V16;
    else if (prefs_.labVoices == 32) voices_ = model::LabVoicesChoice::V32;
    else if (prefs_.labVoices == 64) voices_ = model::LabVoicesChoice::V64;
    else if (prefs_.labVoices == 128) voices_ = model::LabVoicesChoice::V128;
    else voices_ = model::LabVoicesChoice::Auto;
    glide_ = static_cast<model::LabGlideChoice>(std::clamp(prefs_.labGlide, 0, 2));
    source_ = static_cast<model::LabSourceType>(std::clamp(prefs_.labSource, 0, 8));
    filterFamily_ = static_cast<model::LabFilterFamily>(std::clamp(prefs_.labFilterFamily, 0, 8));
    modSource_ = static_cast<model::LabModSource>(std::clamp(prefs_.labModSource, 0, 7));
    layerMode_ = static_cast<model::LabLayerMode>(std::clamp(prefs_.labLayerMode, 0, 4));
    velocityMod_ = prefs_.labVelocityMod;
    keyTrack_ = prefs_.labKeyTrack;
    perNoteDrift_ = prefs_.labPerNoteDrift;
    autoPlayClock_ = prefs_.labAutoPlayClock;
    blendFlavourTags_ = prefs_.labBlendFlavourTags;
    selectedInstrTags_ = prefs_.labInstrumentFlavourTags;
    selectedFxTags_ = prefs_.labFxTags;
    explicitFxStageIds_ = prefs_.labExplicitFxStageIds;
    wrapFxInSubgraph_ = prefs_.labWrapFxInSubgraph;
    panelTheme_ = (prefs_.labPanelTheme == 1) ? model::LabPanelTheme::Day : model::LabPanelTheme::Night;
    panelSkin_ = static_cast<model::LabPanelSkinChoice>(std::clamp(prefs_.labPanelSkin, 0, 5));
    panelLayout_ = static_cast<model::LabPanelLayoutChoice>(std::clamp(prefs_.labPanelLayout, 0, 4));
    useWebViewSkin_ = prefs_.labUseWebViewSkin;

    titleLbl_.setFont(juce::FontOptions(12.5f, juce::Font::bold));
    titleLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::InterfaceText));
    titleLbl_.setMinimumHorizontalScale(0.75f);
    addAndMakeVisible(titleLbl_);

    subtitleLbl_.setFont(juce::FontOptions(9.5f, juce::Font::bold));
    subtitleLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
    addAndMakeVisible(subtitleLbl_);

    patchTypeLbl_.setFont(11.0f);
    patchTypeLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    addAndMakeVisible(patchTypeLbl_);

    patchTypeCombo_.addItemList({"Instrument", "FX Chain", "Drum Kit", "MIDI FX", "Granular", "Mastering", "ZDF / Datit"}, 1);
    patchTypeCombo_.setSelectedId(static_cast<int>(mode_) + 1, juce::dontSendNotification);
    patchTypeCombo_.onChange = [this]() {
        setLabMode(static_cast<model::LabMode>(std::clamp(patchTypeCombo_.getSelectedId() - 1, 0, 6)));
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
        hdr.setLookAndFeel(labLnf_.get());
        addCardChild(hdr);
    };
    initHdr(cardRecipeHdr_, recipeExpanded_);
    initHdr(cardLocksHdr_, locksExpanded_);
    initHdr(cardBuildHdr_, buildExpanded_);
    initHdr(cardPanelHdr_, panelExpanded_);

    auto initLbl = [&](juce::Label& l) {
        l.setFont(11.0f);
        l.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
        addCardChild(l);
    };
    for (auto* l : {&presetLbl_, &archLbl_, &voicingLbl_, &voicesLbl_, &glideLbl_, &sourceLbl_,
                    &layerLbl_, &filterLbl_, &modLbl_, &tagsLbl_, &fxStageLbl_, &fxStageSummaryLbl_,
                    &complexityLbl_, &seedLbl_, &historyLbl_, &creativityLbl_, &panelThemeLbl_,
                    &panelSkinLbl_, &panelLayoutLbl_})
        initLbl(*l);
    fxStageSummaryLbl_.setFont(10.0f);

    auto initValLbl = [&](juce::Label& l, int val) {
        l.setFont(juce::FontOptions(11.0f, juce::Font::bold));
        l.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
        l.setJustificationType(juce::Justification::centredRight);
        l.setText(juce::String(val) + "%", juce::dontSendNotification);
        addCardChild(l);
    };
    initValLbl(complexityValLbl_, isFxLikeMode(mode_) ? prefs_.labFxComplexity : prefs_.labInstrumentComplexity);
    initValLbl(creativityValLbl_, prefs_.labCreativity);

    rebuildPresetCombo();
    presetCombo_.onChange = [this]() {
        const int sid = presetCombo_.getSelectedId();
        const auto& all = model::LabGenerator::builtInPresets();
        const int userBase = 2 + static_cast<int>(all.size());
        if (sid >= 2 && sid < userBase) {
            selectedUserPresetId_.clear();
            applyPresetById(all[static_cast<size_t>(sid - 2)].id);
        } else if (sid >= userBase && static_cast<size_t>(sid - userBase) < prefs_.userLabPresets.size()) {
            const auto& up = prefs_.userLabPresets[static_cast<size_t>(sid - userBase)];
            selectedUserPresetId_ = up.id;
            try {
                applyRecipeToUi(model::LabGenerator::recipeFromJson(nlohmann::json::parse(up.recipeJson)));
            } catch (...) {}
            styleSegmentedRow();
        } else {
            selectedUserPresetId_.clear();
            styleSegmentedRow();
        }
    };
    addCardChild(presetCombo_);

    presetNameEdit_.setTextToShowWhenEmpty("Preset name...", theme::live(ThemeToken::SecondaryText).withAlpha(0.55f));
    addCardChild(presetNameEdit_);
    savePresetBtn_.onClick = [this]() { saveCurrentAsUserPreset(presetNameEdit_.getText().trim().toStdString()); };
    addCardChild(savePresetBtn_);
    deletePresetBtn_.onClick = [this]() { deleteSelectedUserPreset(); };
    addCardChild(deletePresetBtn_);

    auto initCombo = [&](juce::ComboBox& c, const juce::StringArray& items, int selIdx, std::function<void(int)> onChg) {
        c.addItemList(items, 1);
        c.setSelectedId(selIdx + 1, juce::dontSendNotification);
        c.onChange = [this, &c, cb = std::move(onChg)]() { cb(c.getSelectedId() - 1); applyRecipeToPrefs(); };
        addCardChild(c);
    };
    initCombo(archCombo_, {"Auto", "Keys", "Pad", "Lead", "Bass", "Pluck", "Weird"}, static_cast<int>(architecture_),
              [this](int i) { architecture_ = static_cast<model::LabVoiceArchitecture>(std::clamp(i, 0, 6)); });
    initCombo(voicingCombo_, {"Auto", "Poly", "Mono"}, static_cast<int>(voicing_),
              [this](int i) { setVoicing(static_cast<model::LabVoicing>(std::clamp(i, 0, 2))); });
    initCombo(voicesCombo_, {"Auto", "2 Voices", "4 Voices", "8 Voices", "16 Voices", "32 Voices", "64 Voices", "128 Voices"},
              voicesChoiceToComboIndex(voices_),
              [this](int i) { voices_ = comboIndexToVoicesChoice(i); syncControlsFromState(); });
    initCombo(glideCombo_, {"Auto", "Off", "On"}, static_cast<int>(glide_),
              [this](int i) { glide_ = static_cast<model::LabGlideChoice>(std::clamp(i, 0, 2)); syncControlsFromState(); });
    initCombo(sourceCombo_, {"Auto", "Subtractive", "Supersaw", "Wavetable", "FM", "Additive", "Pluck", "West Coast", "Formant"},
              static_cast<int>(source_),
              [this](int i) { source_ = static_cast<model::LabSourceType>(std::clamp(i, 0, 8)); });
    initCombo(layerCombo_, {"Auto", "Single", "Sub Layer", "Dual Detuned", "Hybrid FM+Sub"}, static_cast<int>(layerMode_),
              [this](int i) { layerMode_ = static_cast<model::LabLayerMode>(std::clamp(i, 0, 4)); });
    initCombo(filterCombo_, {"Auto", "SVF", "Moog Ladder", "Diode 303", "Korg-35", "Oberheim SEM", "LPG Vactrol", "Formant", "Comb"},
              static_cast<int>(filterFamily_),
              [this](int i) { filterFamily_ = static_cast<model::LabFilterFamily>(std::clamp(i, 0, 8)); });
    initCombo(modCombo_, {"Auto", "LFO", "MSEG", "Step LFO 16", "Chaos Lorenz", "Sample & Hold", "Random Walk", "AR Env"},
              static_cast<int>(modSource_),
              [this](int i) { modSource_ = static_cast<model::LabModSource>(std::clamp(i, 0, 7)); });

    auto wireTagList = [&](const std::vector<std::string>& items, std::vector<std::string>& sel,
                           std::vector<std::unique_ptr<juce::TextButton>>& dst) {
        for (const auto& t : items) {
            auto b = std::make_unique<juce::TextButton>(t);
            b->setClickingTogglesState(true);
            b->setToggleState(std::find(sel.begin(), sel.end(), t) != sel.end(), juce::dontSendNotification);
            StudioAccessibility::configureButton(*b, t, "Toggle Lab tag " + t);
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

    const auto& fxStages = model::LabGenerator::availableFxStages();
    for (size_t i = 0; i < fxStages.size(); ++i)
        fxStageCombo_.addItem(fxStages[i].second, static_cast<int>(i) + 1);
    if (!fxStages.empty()) fxStageCombo_.setSelectedId(1, juce::dontSendNotification);
    addCardChild(fxStageCombo_);
    fxStageAddBtn_.onClick = [this]() {
        const auto& all = model::LabGenerator::availableFxStages();
        const int idx = fxStageCombo_.getSelectedId() - 1;
        if (idx >= 0 && static_cast<size_t>(idx) < all.size() && explicitFxStageIds_.size() < 6) {
            explicitFxStageIds_.push_back(all[static_cast<size_t>(idx)].first);
            updateFxStageSummaryLabel();
            applyRecipeToPrefs();
        }
    };
    addCardChild(fxStageAddBtn_);
    fxStageClearBtn_.onClick = [this]() {
        explicitFxStageIds_.clear();
        updateFxStageSummaryLabel();
        applyRecipeToPrefs();
    };
    addCardChild(fxStageClearBtn_);
    updateFxStageSummaryLabel();

    complexitySlider_.setRange(1.0, 100.0, 1.0);
    complexitySlider_.setValue(isFxLikeMode(mode_) ? prefs_.labFxComplexity : prefs_.labInstrumentComplexity, juce::dontSendNotification);
    complexitySlider_.setSliderStyle(juce::Slider::LinearHorizontal);
    complexitySlider_.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
    complexitySlider_.setLookAndFeel(labLnf_.get());
    complexitySlider_.onValueChange = [this]() {
        complexityValLbl_.setText(juce::String(static_cast<int>(complexitySlider_.getValue())) + "%", juce::dontSendNotification);
        applyRecipeToPrefs();
    };
    addCardChild(complexitySlider_);

    auto initRingToggle = [&](juce::ToggleButton& tb, bool state, const char* desc, std::function<void()> cb) {
        tb.setLookAndFeel(labLnf_.get());
        tb.setToggleState(state, juce::dontSendNotification);
        tb.setTitle(tb.getButtonText());
        tb.setDescription(desc);
        tb.onClick = std::move(cb);
        addCardChild(tb);
    };
    initRingToggle(velModToggle_, velocityMod_, "Scale filter cutoff by MIDI velocity", [this]() { velocityMod_ = velModToggle_.getToggleState(); applyRecipeToPrefs(); });
    initRingToggle(keyTrackToggle_, keyTrack_, "Track filter cutoff with played pitch", [this]() { keyTrack_ = keyTrackToggle_.getToggleState(); applyRecipeToPrefs(); });
    initRingToggle(driftToggle_, perNoteDrift_, "Add organic per-voice analog pitch drift", [this]() { perNoteDrift_ = driftToggle_.getToggleState(); applyRecipeToPrefs(); });
    initRingToggle(autoClockToggle_, autoPlayClock_, "Attach internal master clock sequencer", [this]() { autoPlayClock_ = autoClockToggle_.getToggleState(); applyRecipeToPrefs(); });
    initRingToggle(blendTagsToggle_, blendFlavourTags_, "Blend acoustic traits from all selected flavour tags", [this]() { blendFlavourTags_ = blendTagsToggle_.getToggleState(); applyRecipeToPrefs(); });

    initRingToggle(lockOscBtn_, false, "Keep Oscillator seed locked during variations", [this]() { setSectionLock(model::LabSectionTarget::Osc, lockOscBtn_.getToggleState()); });
    initRingToggle(lockFltBtn_, false, "Keep Filter seed locked during variations", [this]() { setSectionLock(model::LabSectionTarget::Filter, lockFltBtn_.getToggleState()); });
    initRingToggle(lockEnvBtn_, false, "Keep Envelope seed locked during variations", [this]() { setSectionLock(model::LabSectionTarget::Env, lockEnvBtn_.getToggleState()); });
    initRingToggle(lockModBtn_, false, "Keep Modulation seed locked during variations", [this]() { setSectionLock(model::LabSectionTarget::Mod, lockModBtn_.getToggleState()); });
    initRingToggle(lockFxBtn_, false, "Keep FX chain seed locked during variations", [this]() { setSectionLock(model::LabSectionTarget::Fx, lockFxBtn_.getToggleState()); });
    initRingToggle(lockPanelBtn_, false, "Preserve Front Panel skin & colors across generations", [this]() { setSectionLock(model::LabSectionTarget::Panel, lockPanelBtn_.getToggleState()); });

    auto wireReroll = [&](juce::TextButton& b, model::LabSectionTarget tgt, const char* nm) {
        b.onClick = [this, tgt]() { triggerSectionReroll(tgt); };
        StudioAccessibility::configureButton(b, nm, nm);
        addCardChild(b);
    };
    wireReroll(rerollOscBtn_, model::LabSectionTarget::Osc, "Re-roll Oscillator");
    wireReroll(rerollFltBtn_, model::LabSectionTarget::Filter, "Re-roll Filter");
    wireReroll(rerollEnvBtn_, model::LabSectionTarget::Env, "Re-roll Envelope");
    wireReroll(rerollModBtn_, model::LabSectionTarget::Mod, "Re-roll Modulation");
    wireReroll(rerollFxBtn_, model::LabSectionTarget::Fx, "Re-roll FX Chain");
    wireReroll(rerollPanelBtn_, model::LabSectionTarget::Panel, "Re-roll Panel");

    initRingToggle(createNewToggle_, createNewPatch_, "Replace active patch instead of appending", [this]() { setCreateNewPatch(createNewToggle_.getToggleState()); });
    initRingToggle(wrapFxToggle_, wrapFxInSubgraph_, "Wrap FX stages inside a reusable subgraph", [this]() {
        wrapFxInSubgraph_ = wrapFxToggle_.getToggleState();
        refreshDestinationCaption(activeContainerDoc_, activeContainerId_, selectedNodeId_);
        applyRecipeToPrefs();
    });
    initRingToggle(replaceSubToggle_, replaceSelectedSubgraph_, "Replace inner graph of selected subgraph", [this]() { setReplaceSelectedSubgraph(replaceSubToggle_.getToggleState()); });
    initRingToggle(generatePanelToggle_, generateFrontPanel_, "Automatically build a matched Front Panel", [this]() {
        generateFrontPanel_ = generatePanelToggle_.getToggleState();
    });
    initRingToggle(useWebViewToggle_, useWebViewSkin_, "Generate an offline HTML/CSS/JS WebView2 skin", [this]() {
        useWebViewSkin_ = useWebViewToggle_.getToggleState();
        applyRecipeToPrefs();
    });

    seedEdit_.setTextToShowWhenEmpty("Auto", theme::live(ThemeToken::SecondaryText).withAlpha(0.55f));
    seedEdit_.onTextChange = [this]() {
        const auto s = seedEdit_.getText().trim();
        seedValue_ = s.isEmpty() ? 0u : static_cast<uint32_t>(std::max(0, s.getIntValue()));
        updateFavoriteButtonState();
    };
    addCardChild(seedEdit_);

    diceBtn_.onClick = [this]() {
        seedValue_ = static_cast<uint32_t>(juce::Random::getSystemRandom().nextInt(999999) + 1);
        seedEdit_.setText(juce::String(seedValue_), juce::dontSendNotification);
        updateFavoriteButtonState();
    };
    addCardChild(diceBtn_);
    varyBtn_.onClick = [this]() { triggerVariation(); };
    addCardChild(varyBtn_);
    abSeedBtn_.setEnabled(false);
    abSeedBtn_.onClick = [this]() { toggleAbSeed(); };
    addCardChild(abSeedBtn_);

    rebuildHistoryCombo();
    historyCombo_.onChange = [this]() {
        const int idx = historyCombo_.getSelectedId() - 2;
        if (idx >= 0) selectHistoryIndex(static_cast<size_t>(idx));
    };
    addCardChild(historyCombo_);
    favSeedBtn_.onClick = [this]() { toggleCurrentSeedFavorite(); };
    addCardChild(favSeedBtn_);
    breedBtn_.onClick = [this]() { triggerBreedWithHistory(); };
    addCardChild(breedBtn_);

    sanityBadgeLbl_.setFont(10.5f);
    sanityBadgeLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::WireCv));
    sanityBadgeLbl_.setText("Acoustic Sanity Gate: Armed", juce::dontSendNotification);
    addCardChild(sanityBadgeLbl_);

    creativitySlider_.setRange(1.0, 100.0, 1.0);
    creativitySlider_.setValue(prefs_.labCreativity, juce::dontSendNotification);
    creativitySlider_.setSliderStyle(juce::Slider::LinearHorizontal);
    creativitySlider_.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
    creativitySlider_.setLookAndFeel(labLnf_.get());
    creativitySlider_.onValueChange = [this]() {
        creativityValLbl_.setText(juce::String(static_cast<int>(creativitySlider_.getValue())) + "%", juce::dontSendNotification);
        applyRecipeToPrefs();
    };
    addCardChild(creativitySlider_);

    initCombo(themeCombo_, {"Night", "Day"}, panelTheme_ == model::LabPanelTheme::Day ? 1 : 0,
              [this](int i) { panelTheme_ = (i == 1) ? model::LabPanelTheme::Day : model::LabPanelTheme::Night; syncControlsFromState(); });
    initCombo(panelSkinCombo_, {"Auto", "Obsidian Cyan", "808 Analog", "Nacre Pearl", "Glass Light", "Deep Navy"},
              static_cast<int>(panelSkin_),
              [this](int i) { panelSkin_ = static_cast<model::LabPanelSkinChoice>(std::clamp(i, 0, 5)); });
    initCombo(panelLayoutCombo_, {"Auto", "Boxed Rack", "Split Cockpit", "Frameless Shader", "Pixel Flat"},
              static_cast<int>(panelLayout_),
              [this](int i) { panelLayout_ = static_cast<model::LabPanelLayoutChoice>(std::clamp(i, 0, 4)); });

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

    // Complete accessibility metadata for every focusable control
    StudioAccessibility::configureCombo(patchTypeCombo_, "Lab Patch Mode");
    StudioAccessibility::configureCombo(presetCombo_, "Lab Recipe Preset");
    StudioAccessibility::configureControlMetadata(presetNameEdit_, "User Preset Name", "Name to save current Lab recipe", true);
    StudioAccessibility::configureButton(savePresetBtn_, "Save User Lab Preset", "Save current recipe to custom presets");
    StudioAccessibility::configureButton(deletePresetBtn_, "Delete User Lab Preset", "Delete selected custom preset");
    StudioAccessibility::configureCombo(archCombo_, "Voice Architecture");
    StudioAccessibility::configureCombo(voicingCombo_, "Voicing Mode");
    StudioAccessibility::configureCombo(voicesCombo_, "Polyphony Voices");
    StudioAccessibility::configureCombo(glideCombo_, "Pitch Glide Mode");
    StudioAccessibility::configureCombo(sourceCombo_, "Oscillator Source Engine");
    StudioAccessibility::configureCombo(layerCombo_, "Oscillator Layer Mode");
    StudioAccessibility::configureCombo(filterCombo_, "Filter Topology Family");
    StudioAccessibility::configureCombo(modCombo_, "Modulation Source Engine");
    StudioAccessibility::configureCombo(fxStageCombo_, "Ordered FX Stage Picker");
    StudioAccessibility::configureButton(fxStageAddBtn_, "Add FX Stage", "Append selected FX stage to explicit chain");
    StudioAccessibility::configureButton(fxStageClearBtn_, "Clear FX Stages", "Clear ordered explicit FX chain");
    StudioAccessibility::configureCombo(historyCombo_, "Seed History");
    historyCombo_.setDescription("Recall previous or favorited Lab seeds");
    StudioAccessibility::configureButton(favSeedBtn_, "Favorite Seed", "Star or unstar current seed in history");
    StudioAccessibility::configureButton(breedBtn_, "Breed Recipes", "Crossbreed current recipe with selected history entry");
    StudioAccessibility::configureCombo(themeCombo_, "Front Panel Theme");
    StudioAccessibility::configureCombo(panelSkinCombo_, "Front Panel Skin");
    StudioAccessibility::configureCombo(panelLayoutCombo_, "Front Panel Layout");
    StudioAccessibility::configureSlider(complexitySlider_, "Graph Complexity", "%");
    StudioAccessibility::configureSlider(creativitySlider_, "Harmonic & Modulation Creativity", "%");
    StudioAccessibility::configureControlMetadata(seedEdit_, "Deterministic Seed", "Numeric seed for repeatable Lab synthesis", true);
    StudioAccessibility::configureButton(diceBtn_, "Random Seed", "Roll a new deterministic random seed");
    StudioAccessibility::configureButton(varyBtn_, "Seed Variation", "Create a +-15% seed and character variation");
    StudioAccessibility::configureButton(abSeedBtn_, "A/B Seed Compare", "Toggle between current and previous recipe seed");
    StudioAccessibility::configureButton(regenPanelBtn_, "Regenerate Front Panel", "Rebuild Front Panel layout cleanly");
    StudioAccessibility::configureButton(generateBtn_, "Generate Lab Patch", "Synthesize full Instrument, Drum, MIDI, Granular, Mastering or ZDF patch");

    syncControlsFromState();
}

LabDrawerComponent::~LabDrawerComponent()
{
    for (juce::Component* c : std::initializer_list<juce::Component*>{
             &complexitySlider_, &creativitySlider_,
             &velModToggle_, &keyTrackToggle_, &driftToggle_, &autoClockToggle_, &blendTagsToggle_,
             &lockOscBtn_, &lockFltBtn_, &lockEnvBtn_, &lockModBtn_, &lockFxBtn_, &lockPanelBtn_,
             &createNewToggle_, &wrapFxToggle_, &replaceSubToggle_, &generatePanelToggle_, &useWebViewToggle_,
             &cardRecipeHdr_, &cardLocksHdr_, &cardBuildHdr_, &cardPanelHdr_}) {
        c->setLookAndFeel(nullptr);
    }
}

void LabDrawerComponent::setLabMode(model::LabMode mode)
{
    if (mode_ == mode) return;
    applyRecipeToPrefs();
    mode_ = mode;
    patchTypeCombo_.setSelectedId(static_cast<int>(mode_) + 1, juce::dontSendNotification);
    const int comp = isFxLikeMode(mode_) ? prefs_.labFxComplexity : prefs_.labInstrumentComplexity;
    complexitySlider_.setValue(comp, juce::dontSendNotification);
    complexityValLbl_.setText(juce::String(comp) + "%", juce::dontSendNotification);
    tagsLbl_.setText(isFxLikeMode(mode_) ? "FX Chain Tags" : "Flavour Tags", juce::dontSendNotification);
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
    deletePresetBtn_.setEnabled(!selectedUserPresetId_.empty());
    deletePresetBtn_.setAlpha(!selectedUserPresetId_.empty() ? 1.0f : 0.40f);
    breedBtn_.setEnabled(!prefs_.labSeedHistory.empty());
    breedBtn_.setAlpha(!prefs_.labSeedHistory.empty() ? 1.0f : 0.42f);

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
    updateFavoriteButtonState();
}

void LabDrawerComponent::syncControlsFromState()
{
    styleSegmentedRow();
    refreshDestinationCaption(activeContainerDoc_, activeContainerId_, selectedNodeId_);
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
