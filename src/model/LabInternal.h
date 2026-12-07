#pragma once
#include "plugit/model/LabEngine.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/NodeRegistry.h"
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace plugit::model::detail {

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
    std::mt19937& rng,
    const nodes::NodeRegistry& registry,
    bool isInsideSubgraphOrContainer,
    float originX,
    float originY);

void buildLabInstrumentGraph(
    PatchDocument& targetDoc,
    const LabRecipe& recipe,
    LabPlannedVoiceAndFx& plan,
    std::mt19937& rng,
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

void populateLabFrontPanel(
    PatchDocument& doc,
    const LabRecipe& recipe,
    const LabPlannedVoiceAndFx& plan,
    std::mt19937& rng,
    const nodes::NodeRegistry& registry,
    bool preserveValuesAndAmpEnv,
    bool appendMode = false);

[[nodiscard]] LabVoiceArchitecture resolveVoiceArchitecture(
    const LabRecipe& recipe,
    std::string_view chosenFlavour) noexcept;

} // namespace plugit::model::detail
