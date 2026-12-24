#include "plugit/model/LabEngine.h"
#include "LabInternal.h"
#include <algorithm>
#include <cctype>

namespace plugit::model {

const std::vector<std::string>& LabGenerator::availableInstrumentFlavours()
{
    static const std::vector<std::string> kFlavours = {
        "Keys", "Pad", "Lead", "Bass", "Pluck", "Weird",
        "Warm", "Bright", "Glassy", "Punchy", "Lush", "Dirty", "Dreamy", "Metallic",
        "Woody", "Sub", "Airy", "Gritty", "Velvet", "Electric", "Organic", "Razor"
    };
    return kFlavours;
}

const std::vector<std::string>& LabGenerator::availableFxTags()
{
    static const std::vector<std::string> kTags = {
        "Tone", "Drive", "Motion", "Transform", "Space", "Dynamics", "Weird"
    };
    return kTags;
}

namespace detail {

LabVoiceArchitecture resolveVoiceArchitecture(const LabRecipe& recipe, std::string_view chosenFlavour) noexcept
{
    if (recipe.architecture != LabVoiceArchitecture::Auto)
        return recipe.architecture;
    if (chosenFlavour == "Keys" || chosenFlavour == "Warm" || chosenFlavour == "Electric" || chosenFlavour == "Velvet" || chosenFlavour == "Organic")
        return LabVoiceArchitecture::Keys;
    if (chosenFlavour == "Pad" || chosenFlavour == "Lush" || chosenFlavour == "Dreamy" || chosenFlavour == "Airy")
        return LabVoiceArchitecture::Pad;
    if (chosenFlavour == "Lead" || chosenFlavour == "Bright" || chosenFlavour == "Razor" || chosenFlavour == "Metallic" || chosenFlavour == "Glassy")
        return LabVoiceArchitecture::Lead;
    if (chosenFlavour == "Bass" || chosenFlavour == "Sub" || chosenFlavour == "Gritty" || chosenFlavour == "Dirty")
        return LabVoiceArchitecture::Bass;
    if (chosenFlavour == "Pluck" || chosenFlavour == "Woody" || chosenFlavour == "Punchy" || recipe.source == LabSourceType::Pluck)
        return LabVoiceArchitecture::Pluck;
    if (chosenFlavour == "Weird")
        return LabVoiceArchitecture::Weird;
    if (recipe.voicing == LabVoicing::Mono)
        return LabVoiceArchitecture::Bass;
    return LabVoiceArchitecture::Keys;
}

} // namespace detail

std::string LabRecipe::computeDisplayTitle(std::string_view chosenFlavour, LabSourceType chosenSource) const
{
    auto srcName = [](LabSourceType s) -> const char* {
        switch (s) {
        case LabSourceType::Subtractive: return "Subtractive";
        case LabSourceType::Supersaw:    return "Supersaw";
        case LabSourceType::Wavetable:   return "Wavetable";
        case LabSourceType::Fm:          return "FM";
        case LabSourceType::Additive:    return "Additive";
        case LabSourceType::Pluck:       return "Pluck";
        case LabSourceType::WestCoast:   return "West Coast";
        case LabSourceType::Formant:     return "Formant";
        case LabSourceType::Auto:        return "Hybrid";
        }
        return "Synth";
    };
    if (mode == LabMode::FxChain)
        return chosenFlavour.empty() ? "Lab FX Chain" : (std::string(chosenFlavour) + " · FX");
    if (mode == LabMode::DrumKit)
        return chosenFlavour.empty() ? "Lab · Drum Kit" : (std::string(chosenFlavour) + " · Drum Kit");
    if (mode == LabMode::MidiFx)
        return chosenFlavour.empty() ? "Lab · MIDI FX" : (std::string(chosenFlavour) + " · MIDI FX");
    if (mode == LabMode::Granular)
        return chosenFlavour.empty() ? "Lab · Granular" : (std::string(chosenFlavour) + " · Granular");
    if (mode == LabMode::Mastering)
        return chosenFlavour.empty() ? "Lab · Mastering" : (std::string(chosenFlavour) + " · Mastering");
    if (mode == LabMode::ZdfPhysical)
        return chosenFlavour.empty() ? "Lab · ZDF/Datit" : (std::string(chosenFlavour) + " · ZDF/Datit");
    std::string flav = chosenFlavour.empty() ? "Studio" : std::string(chosenFlavour);
    if (glide == LabGlideChoice::On)
        flav += " Glide";
    return flav + " · " + srcName(chosenSource);
}

std::string LabGenerator::describeTargetDestination(
    const LabRecipe& recipe,
    const PatchDocument& rootDoc,
    const PatchDocument* activeSubgraphDoc,
    uint64_t activeContainerNodeId)
{
    const bool inSubgraph = (activeSubgraphDoc != nullptr && activeContainerNodeId != 0);
    std::string containerLabel = "Container";
    if (inSubgraph) {
        if (const auto* cn = rootDoc.findNodeRecursive(activeContainerNodeId))
            containerLabel = cn->label;
    }

    if (recipe.replaceSelectedSubgraph && recipe.selectedSubgraphNodeId != 0) {
        if (const auto* sn = rootDoc.findNodeRecursive(recipe.selectedSubgraphNodeId)) {
            if (sn->typeId == "mod.subgraph" || sn->typeId == "core.macro_group" || sn->typeId == "mod.module") {
                return "Target: Replace inner processing of '" + sn->label + "' (preserving boundary I/O ports)";
            }
        }
    }
    if (recipe.mode == LabMode::FxChain || recipe.mode == LabMode::Mastering) {
        if (recipe.replaceSelectedSubgraph && inSubgraph)
            return "Target: Replace current subgraph '" + containerLabel + "'";
        if (recipe.wrapFxInSubgraph)
            return inSubgraph ? ("Target: Wrapped FX Subgraph inside '" + containerLabel + "'")
                              : "Target: Wrapped FX Subgraph at Root";
    }

    if (recipe.createNewPatch) {
        if (inSubgraph)
            return "Target: Replace inner graph of '" + containerLabel + "' only";
        switch (recipe.mode) {
        case LabMode::Instrument:  return "Target: New Root Instrument Patch";
        case LabMode::FxChain:     return "Target: New Root FX Patch";
        case LabMode::DrumKit:     return "Target: New Root Drum Kit Patch";
        case LabMode::MidiFx:      return "Target: New Root MIDI FX Patch";
        case LabMode::Granular:    return "Target: New Root Granular Patch";
        case LabMode::Mastering:   return "Target: New Root Mastering Patch";
        case LabMode::ZdfPhysical: return "Target: New Root ZDF / Datit Patch";
        }
    }
    return inSubgraph ? ("Target: Append to '" + containerLabel + "'") : "Target: Append to Root Patch";
}

} // namespace plugit::model
