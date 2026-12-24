#include "plugit/editor/LabDrawerComponent.h"
#include <algorithm>
#include <chrono>

namespace plugit::editor {

namespace {

int voicesToIdx(model::LabVoicesChoice v) noexcept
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

const char* modeCategoryLabel(model::LabMode m) noexcept
{
    switch (m) {
    case model::LabMode::Instrument:  return "Instrument";
    case model::LabMode::FxChain:     return "FX Chain";
    case model::LabMode::DrumKit:     return "Drum Kit";
    case model::LabMode::MidiFx:      return "MIDI FX";
    case model::LabMode::Granular:    return "Granular";
    case model::LabMode::Mastering:   return "Mastering";
    case model::LabMode::ZdfPhysical: return "ZDF / Datit";
    }
    return "Instrument";
}

} // namespace

void LabDrawerComponent::applyRecipeToPrefs() const
{
    prefs_.labMode = static_cast<int>(mode_);
    prefs_.labArchitecture = static_cast<int>(architecture_);
    prefs_.labVoicing = static_cast<int>(voicing_);
    prefs_.labVoices = static_cast<int>(voices_);
    prefs_.labGlide = static_cast<int>(glide_);
    prefs_.labSource = static_cast<int>(source_);
    prefs_.labFilterFamily = static_cast<int>(filterFamily_);
    prefs_.labModSource = static_cast<int>(modSource_);
    prefs_.labLayerMode = static_cast<int>(layerMode_);
    prefs_.labVelocityMod = velocityMod_;
    prefs_.labKeyTrack = keyTrack_;
    prefs_.labPerNoteDrift = perNoteDrift_;
    prefs_.labAutoPlayClock = autoPlayClock_;
    prefs_.labBlendFlavourTags = blendFlavourTags_;
    prefs_.labInstrumentFlavourTags = selectedInstrTags_;
    prefs_.labFxTags = selectedFxTags_;
    prefs_.labExplicitFxStageIds = explicitFxStageIds_;
    if (mode_ == model::LabMode::FxChain || mode_ == model::LabMode::Mastering)
        prefs_.labFxComplexity = static_cast<int>(complexitySlider_.getValue());
    else
        prefs_.labInstrumentComplexity = static_cast<int>(complexitySlider_.getValue());
    prefs_.labCreativity = static_cast<int>(creativitySlider_.getValue());
    prefs_.labPanelTheme = (panelTheme_ == model::LabPanelTheme::Day) ? 1 : 0;
    prefs_.labPanelSkin = static_cast<int>(panelSkin_);
    prefs_.labPanelLayout = static_cast<int>(panelLayout_);
    prefs_.labUseWebViewSkin = useWebViewSkin_;
    prefs_.labWrapFxInSubgraph = wrapFxInSubgraph_;
    prefs_.save();
}

void LabDrawerComponent::applyRecipeToUi(const model::LabRecipe& r)
{
    mode_ = r.mode;
    architecture_ = r.architecture;
    voicing_ = r.voicing;
    voices_ = r.voices;
    glide_ = r.glide;
    source_ = r.source;
    filterFamily_ = r.filterFamily;
    modSource_ = r.modSource;
    layerMode_ = r.layerMode;
    velocityMod_ = r.velocityMod;
    keyTrack_ = r.keyTrack;
    perNoteDrift_ = r.perNoteDrift;
    autoPlayClock_ = r.autoPlayClock;
    blendFlavourTags_ = r.blendFlavourTags;
    selectedInstrTags_ = r.instrumentFlavourTags;
    selectedFxTags_ = r.fxTags;
    explicitFxStageIds_ = r.explicitFxStageIds;
    wrapFxInSubgraph_ = r.wrapFxInSubgraph;
    generateFrontPanel_ = r.generateFrontPanel;
    panelTheme_ = r.panelTheme;
    panelSkin_ = r.panelSkin;
    panelLayout_ = r.panelLayout;
    useWebViewSkin_ = r.useWebViewSkin;
    seedValue_ = r.seed;
    sectionLocks_ = r.sectionLocks;
    lastSectionSeeds_ = r.sectionSeeds;

    patchTypeCombo_.setSelectedId(static_cast<int>(mode_) + 1, juce::dontSendNotification);
    archCombo_.setSelectedId(static_cast<int>(architecture_) + 1, juce::dontSendNotification);
    voicingCombo_.setSelectedId(static_cast<int>(voicing_) + 1, juce::dontSendNotification);
    voicesCombo_.setSelectedId(voicesToIdx(voices_) + 1, juce::dontSendNotification);
    glideCombo_.setSelectedId(static_cast<int>(glide_) + 1, juce::dontSendNotification);
    sourceCombo_.setSelectedId(static_cast<int>(source_) + 1, juce::dontSendNotification);
    layerCombo_.setSelectedId(static_cast<int>(layerMode_) + 1, juce::dontSendNotification);
    filterCombo_.setSelectedId(static_cast<int>(filterFamily_) + 1, juce::dontSendNotification);
    modCombo_.setSelectedId(static_cast<int>(modSource_) + 1, juce::dontSendNotification);
    themeCombo_.setSelectedId(panelTheme_ == model::LabPanelTheme::Day ? 2 : 1, juce::dontSendNotification);
    panelSkinCombo_.setSelectedId(static_cast<int>(panelSkin_) + 1, juce::dontSendNotification);
    panelLayoutCombo_.setSelectedId(static_cast<int>(panelLayout_) + 1, juce::dontSendNotification);

    velModToggle_.setToggleState(velocityMod_, juce::dontSendNotification);
    keyTrackToggle_.setToggleState(keyTrack_, juce::dontSendNotification);
    driftToggle_.setToggleState(perNoteDrift_, juce::dontSendNotification);
    autoClockToggle_.setToggleState(autoPlayClock_, juce::dontSendNotification);
    blendTagsToggle_.setToggleState(blendFlavourTags_, juce::dontSendNotification);
    wrapFxToggle_.setToggleState(wrapFxInSubgraph_, juce::dontSendNotification);
    generatePanelToggle_.setToggleState(generateFrontPanel_, juce::dontSendNotification);
    useWebViewToggle_.setToggleState(useWebViewSkin_, juce::dontSendNotification);

    lockOscBtn_.setToggleState(sectionLocks_.lockOsc, juce::dontSendNotification);
    lockFltBtn_.setToggleState(sectionLocks_.lockFilter, juce::dontSendNotification);
    lockEnvBtn_.setToggleState(sectionLocks_.lockEnv, juce::dontSendNotification);
    lockModBtn_.setToggleState(sectionLocks_.lockMod, juce::dontSendNotification);
    lockFxBtn_.setToggleState(sectionLocks_.lockFx, juce::dontSendNotification);
    lockPanelBtn_.setToggleState(sectionLocks_.lockPanel, juce::dontSendNotification);

    const bool isFxOnly = (mode_ == model::LabMode::FxChain || mode_ == model::LabMode::Mastering);
    const int comp = isFxOnly ? r.fxComplexity : r.instrumentComplexity;
    complexitySlider_.setValue(comp, juce::dontSendNotification);
    complexityValLbl_.setText(juce::String(comp) + "%", juce::dontSendNotification);
    creativitySlider_.setValue(r.creativity, juce::dontSendNotification);
    creativityValLbl_.setText(juce::String(r.creativity) + "%", juce::dontSendNotification);
    seedEdit_.setText(seedValue_ > 0 ? juce::String(seedValue_) : juce::String(), juce::dontSendNotification);
    tagsLbl_.setText(isFxOnly ? "FX Chain Tags" : "Flavour Tags", juce::dontSendNotification);

    for (auto& b : instrTagButtons_) {
        const std::string t = b->getButtonText().toStdString();
        b->setToggleState(std::find(selectedInstrTags_.begin(), selectedInstrTags_.end(), t) != selectedInstrTags_.end(), juce::dontSendNotification);
    }
    for (auto& b : fxTagButtons_) {
        const std::string t = b->getButtonText().toStdString();
        b->setToggleState(std::find(selectedFxTags_.begin(), selectedFxTags_.end(), t) != selectedFxTags_.end(), juce::dontSendNotification);
    }
    updateFxStageSummaryLabel();
    syncControlsFromState();
    applyRecipeToPrefs();
    resized();
}

void LabDrawerComponent::applyPresetById(std::string_view presetIdOrName)
{
    model::LabRecipePresetInfo p;
    if (model::LabGenerator::tryFindPreset(presetIdOrName, p)) {
        applyRecipeToUi(p.recipe);
        return;
    }
    for (const auto& up : prefs_.userLabPresets) {
        if (up.id == presetIdOrName || up.name == presetIdOrName) {
            selectedUserPresetId_ = up.id;
            try {
                applyRecipeToUi(model::LabGenerator::recipeFromJson(nlohmann::json::parse(up.recipeJson)));
            } catch (...) {}
            return;
        }
    }
}

void LabDrawerComponent::rebuildPresetCombo()
{
    presetCombo_.clear(juce::dontSendNotification);
    presetCombo_.addItem("Custom Recipe", 1);
    const auto& builtIns = model::LabGenerator::builtInPresets();
    for (size_t i = 0; i < builtIns.size(); ++i)
        presetCombo_.addItem("[" + builtIns[i].category + "] " + builtIns[i].name, static_cast<int>(i) + 2);
    const int userBase = 2 + static_cast<int>(builtIns.size());
    int selId = 1;
    for (size_t i = 0; i < prefs_.userLabPresets.size(); ++i) {
        const auto& up = prefs_.userLabPresets[i];
        presetCombo_.addItem("[User · " + up.category + "] " + up.name, userBase + static_cast<int>(i));
        if (!selectedUserPresetId_.empty() && up.id == selectedUserPresetId_)
            selId = userBase + static_cast<int>(i);
    }
    presetCombo_.setSelectedId(selId, juce::dontSendNotification);
}

void LabDrawerComponent::saveCurrentAsUserPreset(const std::string& rawName)
{
    const std::string clean = rawName.empty() ? ("Lab Preset " + std::to_string(prefs_.userLabPresets.size() + 1)) : rawName;
    const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    UserLabPreset up;
    up.id = "user_" + std::to_string(nowMs) + "_" + std::to_string(prefs_.userLabPresets.size());
    up.name = clean;
    up.category = modeCategoryLabel(mode_);
    up.recipeJson = model::LabGenerator::recipeToJson(currentRecipe()).dump();
    prefs_.userLabPresets.push_back(up);
    selectedUserPresetId_ = up.id;
    prefs_.save();
    presetNameEdit_.clear();
    rebuildPresetCombo();
    styleSegmentedRow();
}

bool LabDrawerComponent::deleteSelectedUserPreset()
{
    if (selectedUserPresetId_.empty())
        return false;
    const auto before = prefs_.userLabPresets.size();
    prefs_.userLabPresets.erase(
        std::remove_if(prefs_.userLabPresets.begin(), prefs_.userLabPresets.end(),
                       [&](const UserLabPreset& u) { return u.id == selectedUserPresetId_; }),
        prefs_.userLabPresets.end());
    const bool removed = (prefs_.userLabPresets.size() != before);
    if (removed) {
        selectedUserPresetId_.clear();
        prefs_.save();
        rebuildPresetCombo();
        styleSegmentedRow();
    }
    return removed;
}

void LabDrawerComponent::rebuildHistoryCombo()
{
    historyCombo_.clear(juce::dontSendNotification);
    historyCombo_.addItem("Seed History (" + juce::String(static_cast<int>(prefs_.labSeedHistory.size())) + ")", 1);
    for (size_t i = 0; i < prefs_.labSeedHistory.size(); ++i) {
        const auto& e = prefs_.labSeedHistory[i];
        juce::String label = (e.isFavorite ? "* " : "") + juce::String(e.seed) + " · " + juce::String(e.title);
        historyCombo_.addItem(label, static_cast<int>(i) + 2);
    }
    historyCombo_.setSelectedId(1, juce::dontSendNotification);
}

void LabDrawerComponent::recordSeedInHistory(const model::LabGenerationSummary& sum, const model::LabRecipe& rec)
{
    if (sum.seedUsed == 0u) return;
    model::LabRecipe stored = rec;
    stored.seed = sum.seedUsed;
    stored.sectionSeeds = sum.sectionSeedsUsed;

    for (auto& existing : prefs_.labSeedHistory) {
        if (existing.seed == sum.seedUsed) {
            existing.title = sum.generatedName;
            existing.mode = static_cast<int>(rec.mode);
            existing.recipeJson = model::LabGenerator::recipeToJson(stored).dump();
            prefs_.save();
            rebuildHistoryCombo();
            return;
        }
    }

    LabSeedHistoryEntry entry;
    entry.seed = sum.seedUsed;
    entry.title = sum.generatedName;
    entry.mode = static_cast<int>(rec.mode);
    entry.recipeJson = model::LabGenerator::recipeToJson(stored).dump();
    prefs_.labSeedHistory.insert(prefs_.labSeedHistory.begin(), std::move(entry));

    // Keep up to 24 non-favorite entries; NEVER evict favorited seeds!
    size_t nonFavCount = 0;
    for (auto it = prefs_.labSeedHistory.begin(); it != prefs_.labSeedHistory.end(); ) {
        if (!it->isFavorite) {
            if (++nonFavCount > 24) { it = prefs_.labSeedHistory.erase(it); continue; }
        }
        ++it;
    }
    prefs_.save();
    rebuildHistoryCombo();
}

void LabDrawerComponent::toggleCurrentSeedFavorite()
{
    const uint32_t targetSeed = (seedValue_ != 0u) ? seedValue_ : lastSummary_.seedUsed;
    if (targetSeed == 0u) return;
    bool found = false;
    for (auto& e : prefs_.labSeedHistory) {
        if (e.seed == targetSeed) {
            e.isFavorite = !e.isFavorite;
            found = true;
            break;
        }
    }
    if (!found) {
        model::LabRecipe r = currentRecipe();
        r.seed = targetSeed;
        r.sectionSeeds = lastSectionSeeds_;
        prefs_.labSeedHistory.insert(prefs_.labSeedHistory.begin(), LabSeedHistoryEntry{
            targetSeed, lastSummary_.generatedName.empty() ? ("Seed " + std::to_string(targetSeed)) : lastSummary_.generatedName,
            static_cast<int>(r.mode), model::LabGenerator::recipeToJson(r).dump(), true
        });
    }
    prefs_.save();
    rebuildHistoryCombo();
    updateFavoriteButtonState();
}

void LabDrawerComponent::updateFavoriteButtonState()
{
    const uint32_t targetSeed = (seedValue_ != 0u) ? seedValue_ : lastSummary_.seedUsed;
    bool isFav = false;
    for (const auto& e : prefs_.labSeedHistory) {
        if (e.seed == targetSeed && e.isFavorite) { isFav = true; break; }
    }
    favSeedBtn_.setButtonText(isFav ? "Fav *" : "Fav");
    favSeedBtn_.setColour(juce::TextButton::buttonColourId,
                          isFav ? theme::live(ThemeToken::MainAccent).withAlpha(0.28f) : theme::live(ThemeToken::NodeBody));
}

void LabDrawerComponent::selectHistoryIndex(size_t idx)
{
    if (idx >= prefs_.labSeedHistory.size()) return;
    try {
        applyRecipeToUi(model::LabGenerator::recipeFromJson(nlohmann::json::parse(prefs_.labSeedHistory[idx].recipeJson)));
        triggerGenerate();
    } catch (...) {}
}

void LabDrawerComponent::triggerBreedWithHistory()
{
    if (prefs_.labSeedHistory.empty()) return;
    size_t mateIdx = 0;
    const uint32_t curSeed = (seedValue_ != 0u) ? seedValue_ : lastSummary_.seedUsed;
    if (prefs_.labSeedHistory.size() >= 2 && prefs_.labSeedHistory[0].seed == curSeed)
        mateIdx = 1;
    try {
        const auto parentA = currentRecipe();
        const auto parentB = model::LabGenerator::recipeFromJson(nlohmann::json::parse(prefs_.labSeedHistory[mateIdx].recipeJson));
        const uint32_t breedSeed = static_cast<uint32_t>(juce::Random::getSystemRandom().nextInt(999999) + 1);
        const auto child = model::LabGenerator::breedRecipes(parentA, parentB, breedSeed);
        applyRecipeToUi(child);
        triggerGenerate();
    } catch (...) {}
}

void LabDrawerComponent::updateFxStageSummaryLabel()
{
    if (explicitFxStageIds_.empty()) {
        fxStageSummaryLbl_.setText("Slots: Auto (from tags)", juce::dontSendNotification);
        return;
    }
    juce::String s = "Slots: ";
    const auto& all = model::LabGenerator::availableFxStages();
    for (size_t i = 0; i < explicitFxStageIds_.size(); ++i) {
        if (i > 0) s += " > ";
        juce::String label = explicitFxStageIds_[i];
        for (const auto& [tid, nm] : all) {
            if (tid == explicitFxStageIds_[i]) { label = nm; break; }
        }
        s += label;
    }
    fxStageSummaryLbl_.setText(s, juce::dontSendNotification);
}

} // namespace plugit::editor
