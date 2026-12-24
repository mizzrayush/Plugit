#pragma once
#include "plugit/model/LabEngine.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/NodeRegistry.h"
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace plugit::model::detail {

struct LabSectionRngs {
    std::mt19937 osc;
    std::mt19937 filter;
    std::mt19937 env;
    std::mt19937 mod;
    std::mt19937 fx;
    std::mt19937 panel;
};

[[nodiscard]] inline uint32_t mixLabSeed(uint32_t s, uint32_t salt) noexcept
{
    uint32_t v = s ^ salt;
    v = (v ^ (v >> 16)) * 0x45d9f3bu;
    v = (v ^ (v >> 16)) * 0x45d9f3bu;
    v = v ^ (v >> 16);
    return (v == 0u) ? 1u : v;
}

[[nodiscard]] inline LabSectionSeeds resolveSectionSeeds(uint32_t baseSeed, const LabRecipe& recipe) noexcept
{
    LabSectionSeeds out;
    out.oscSeed    = (recipe.sectionSeeds.oscSeed    != 0u) ? recipe.sectionSeeds.oscSeed    : mixLabSeed(baseSeed, 0x13579BDFu);
    out.filterSeed = (recipe.sectionSeeds.filterSeed != 0u) ? recipe.sectionSeeds.filterSeed : mixLabSeed(baseSeed, 0x2468ACE1u);
    out.envSeed    = (recipe.sectionSeeds.envSeed    != 0u) ? recipe.sectionSeeds.envSeed    : mixLabSeed(baseSeed, 0x369CF258u);
    out.modSeed    = (recipe.sectionSeeds.modSeed    != 0u) ? recipe.sectionSeeds.modSeed    : mixLabSeed(baseSeed, 0x48AE157Bu);
    out.fxSeed     = (recipe.sectionSeeds.fxSeed     != 0u) ? recipe.sectionSeeds.fxSeed     : mixLabSeed(baseSeed, 0x5AD0379Fu);
    out.panelSeed  = (recipe.sectionSeeds.panelSeed  != 0u) ? recipe.sectionSeeds.panelSeed  : mixLabSeed(baseSeed, 0x6CF259B3u);
    return out;
}

[[nodiscard]] inline LabSectionRngs makeSectionRngs(uint32_t baseSeed, const LabRecipe& recipe, LabSectionSeeds& outUsed)
{
    outUsed = resolveSectionSeeds(baseSeed, recipe);
    return LabSectionRngs{
        std::mt19937(outUsed.oscSeed),
        std::mt19937(outUsed.filterSeed),
        std::mt19937(outUsed.envSeed),
        std::mt19937(outUsed.modSeed),
        std::mt19937(outUsed.fxSeed),
        std::mt19937(outUsed.panelSeed),
    };
}

struct LabKnobSpec {
    uint64_t nodeId = 0;
    std::string typeId;
    std::string paramId;
    std::string label;
    std::string section; // "Oscillator" | "Filter" | "Amp Env" | "Modulation" | "FX: ..." | "Master"
    float value = 0.0f;
};

struct LabPlannedVoiceAndFx {
    uint32_t seedUsed = 1;
    LabSectionSeeds sectionSeedsUsed{};
    std::string chosenFlavour;
    LabVoiceArchitecture architecture = LabVoiceArchitecture::Keys;
    LabSourceType source = LabSourceType::Subtractive;
    uint32_t voices = 8;
    bool mono = false;
    bool glide = false;
    std::vector<std::string> resolvedFxTags;
    std::string generatedTitle;
    uint64_t scopeTapId = 0;
    uint64_t masterOutId = 0;
    uint64_t dryWetNodeId = 0;
    uint64_t fxSubgraphId = 0;
    uint64_t ampAdsrId = 0;
    bool hasDynamicEq = false;
    uint64_t dynamicEqId = 0;
    std::vector<std::pair<std::string, uint64_t>> fxStageNodes;
    std::vector<LabKnobSpec> panelKnobs;
};

void buildVoiceArchitectureChain(
    PatchDocument& targetDoc,
    PatchDocument& voiceDoc,
    uint64_t voiceInfoId,
    uint64_t voiceOutId,
    const LabRecipe& recipe,
    LabPlannedVoiceAndFx& plan,
    LabSectionRngs& rngs,
    const nodes::NodeRegistry& registry,
    bool isInsideSubgraphOrContainer,
    float originX,
    float originY);

void buildLabInstrumentGraph(
    PatchDocument& targetDoc,
    const LabRecipe& recipe,
    LabPlannedVoiceAndFx& plan,
    LabSectionRngs& rngs,
    const nodes::NodeRegistry& registry,
    bool isInsideSubgraphOrContainer,
    float originX,
    float originY);

void buildLabFxChainGraph(
    PatchDocument& targetDoc,
    const LabRecipe& recipe,
    LabPlannedVoiceAndFx& plan,
    std::mt19937& rng,
    const nodes::NodeRegistry& registry,
    uint64_t optionalUpstreamSrcNodeId,
    uint64_t optionalDownstreamDstNodeId,
    bool forceWrapSubgraph,
    float originX,
    float originY);

void buildLabDrumKitGraph(
    PatchDocument& targetDoc,
    const LabRecipe& recipe,
    LabPlannedVoiceAndFx& plan,
    LabSectionRngs& rngs,
    const nodes::NodeRegistry& registry,
    bool isInsideSubgraphOrContainer,
    float originX,
    float originY);

void buildLabMidiFxGraph(
    PatchDocument& targetDoc,
    const LabRecipe& recipe,
    LabPlannedVoiceAndFx& plan,
    LabSectionRngs& rngs,
    const nodes::NodeRegistry& registry,
    bool isInsideSubgraphOrContainer,
    float originX,
    float originY);

void buildLabGranularGraph(
    PatchDocument& targetDoc,
    const LabRecipe& recipe,
    LabPlannedVoiceAndFx& plan,
    LabSectionRngs& rngs,
    const nodes::NodeRegistry& registry,
    bool isInsideSubgraphOrContainer,
    float originX,
    float originY);

void buildLabMasteringGraph(
    PatchDocument& targetDoc,
    const LabRecipe& recipe,
    LabPlannedVoiceAndFx& plan,
    LabSectionRngs& rngs,
    const nodes::NodeRegistry& registry,
    bool isInsideSubgraphOrContainer,
    float originX,
    float originY);

void buildLabZdfPhysicalGraph(
    PatchDocument& targetDoc,
    const LabRecipe& recipe,
    LabPlannedVoiceAndFx& plan,
    LabSectionRngs& rngs,
    const nodes::NodeRegistry& registry,
    bool isInsideSubgraphOrContainer,
    float originX,
    float originY);

void populateLabFrontPanel(
    PatchDocument& doc,
    const LabRecipe& recipe,
    const LabPlannedVoiceAndFx& plan,
    std::mt19937& rng,
    const nodes::NodeRegistry& registry,
    bool preserveValuesAndAmpEnv,
    bool appendMode = false);

void populateLabWebViewSkin(
    PatchDocument& doc,
    const LabRecipe& recipe,
    const LabPlannedVoiceAndFx& plan,
    std::mt19937& rng);

[[nodiscard]] LabVoiceArchitecture resolveVoiceArchitecture(
    const LabRecipe& recipe,
    std::string_view chosenFlavour) noexcept;

} // namespace plugit::model::detail
