#include "plugit/editor/LabDrawerComponent.h"
#include "plugit/editor/ReferenceImageDecoder.h"
#include <algorithm>

namespace plugit::editor {

model::LabRecipe LabDrawerComponent::currentRecipe() const
{
    model::LabRecipe r;
    r.mode = mode_;
    r.voicing = voicing_;
    r.voices = voices_;
    r.glide = glide_;
    r.source = source_;
    r.instrumentFlavourTags = selectedInstrTags_;
    r.fxTags = selectedFxTags_;
    r.instrumentComplexity = prefs_.labInstrumentComplexity;
    r.fxComplexity = prefs_.labFxComplexity;
    if (mode_ == model::LabMode::Instrument) r.instrumentComplexity = static_cast<int>(complexitySlider_.getValue());
    else r.fxComplexity = static_cast<int>(complexitySlider_.getValue());
    r.createNewPatch = createNewPatch_;
    r.wrapFxInSubgraph = wrapFxInSubgraph_;
    r.replaceSelectedSubgraph = replaceSelectedSubgraph_;
    r.selectedSubgraphNodeId = selectedNodeId_;
    r.seed = seedValue_;
    r.generateFrontPanel = generateFrontPanel_;
    r.creativity = static_cast<int>(creativitySlider_.getValue());
    r.panelTheme = panelTheme_;
    return r;
}

void LabDrawerComponent::triggerGenerate()
{
    model::LabRecipe r = currentRecipe();
    model::StyleProfile activeStyle;
    if (prefs_.assistStyleEnabled && !prefs_.assistStyleFolder.empty()) {
        activeStyle = ReferenceImageDecoder::loadStyleFolderWithJuceImages(std::filesystem::path(prefs_.assistStyleFolder));
        if (activeStyle.folderExists) r.optionalStyle = &activeStyle;
    }
    auto* activeDoc = getActiveContainerDoc ? getActiveContainerDoc() : nullptr;
    const uint64_t activeCid = getActiveContainerId ? getActiveContainerId() : 0;
    if (getSelectedNodeId) r.selectedSubgraphNodeId = getSelectedNodeId();
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        lastSummary_ = model::LabGenerator::generate(processor_.patchDocument(), activeDoc, activeCid, r, processor_.registry(), true);
    }
    processor_.recompileGraph();
    sanityBadgeLbl_.setText("Last: " + juce::String(lastSummary_.generatedName) + " | RMS " + juce::String(lastSummary_.sanity.rmsLevel, 3), juce::dontSendNotification);
    if (onPatchGenerated) onPatchGenerated(lastSummary_);
}

void LabDrawerComponent::triggerRegeneratePanel()
{
    model::LabRecipe r = currentRecipe();
    model::StyleProfile activeStyle;
    if (prefs_.assistStyleEnabled && !prefs_.assistStyleFolder.empty()) {
        activeStyle = ReferenceImageDecoder::loadStyleFolderWithJuceImages(std::filesystem::path(prefs_.assistStyleFolder));
        if (activeStyle.folderExists) r.optionalStyle = &activeStyle;
    }
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        lastSummary_ = model::LabGenerator::regenerateFrontPanelOnly(processor_.patchDocument(), r, processor_.registry(), true);
    }
    processor_.recompileGraph();
    if (onPatchGenerated) onPatchGenerated(lastSummary_);
}

void LabDrawerComponent::triggerVariation()
{
    prevSeed_ = seedValue_ != 0 ? seedValue_ : 48271u;
    prevComplexity_ = static_cast<int>(complexitySlider_.getValue());
    prevCreativity_ = static_cast<int>(creativitySlider_.getValue());
    hasPrevSeed_ = true;
    abShowingPrev_ = false;
    const uint32_t nextSeed = ((prevSeed_ ^ 0x9E3779B1u) * 1664525u + 1013904223u) % 999998u + 1u;
    seedValue_ = nextSeed;
    seedEdit_.setText(juce::String(seedValue_), juce::dontSendNotification);
    const int cVal = std::clamp(prevComplexity_ + ((nextSeed % 2u == 0u) ? 14 : -14), 5, 100);
    const int kVal = std::clamp(prevCreativity_ + 15, 0, 100);
    complexitySlider_.setValue(cVal, juce::dontSendNotification);
    complexityValLbl_.setText(juce::String(cVal) + "%", juce::dontSendNotification);
    creativitySlider_.setValue(kVal, juce::dontSendNotification);
    creativityValLbl_.setText(juce::String(kVal) + "%", juce::dontSendNotification);
    abSeedBtn_.setEnabled(true);
    styleSegmentedRow();
    triggerGenerate();
}

void LabDrawerComponent::toggleAbSeed()
{
    if (!hasPrevSeed_) return;
    const uint32_t curSeed = seedValue_;
    const int curComp = static_cast<int>(complexitySlider_.getValue());
    const int curCre = static_cast<int>(creativitySlider_.getValue());
    seedValue_ = prevSeed_;
    complexitySlider_.setValue(prevComplexity_, juce::dontSendNotification);
    complexityValLbl_.setText(juce::String(prevComplexity_) + "%", juce::dontSendNotification);
    creativitySlider_.setValue(prevCreativity_, juce::dontSendNotification);
    creativityValLbl_.setText(juce::String(prevCreativity_) + "%", juce::dontSendNotification);
    prevSeed_ = curSeed;
    prevComplexity_ = curComp;
    prevCreativity_ = curCre;
    abShowingPrev_ = !abShowingPrev_;
    seedEdit_.setText(juce::String(seedValue_), juce::dontSendNotification);
    styleSegmentedRow();
    triggerGenerate();
}

} // namespace plugit::editor
