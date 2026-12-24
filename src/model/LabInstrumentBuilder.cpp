#include "LabInternal.h"
#include "PatchBuilderHelper.h"
#include <algorithm>
#include <vector>

namespace plugit::model::detail {

namespace {

void safeSet(PatchDocument& doc, uint64_t nodeId, const std::string& paramId, float val)
{
    if (const auto* n = doc.findNode(nodeId)) {
        if (n->isParamLocked(paramId))
            return;
    }
    doc.setNodeParam(nodeId, paramId, val, false);
}

LabSourceType chooseSourceForFlavour(const LabRecipe& recipe, LabVoiceArchitecture arch, std::mt19937& rng)
{
    if (recipe.source != LabSourceType::Auto)
        return recipe.source;

    std::vector<LabSourceType> pool;
    switch (arch) {
    case LabVoiceArchitecture::Keys:
        pool = {LabSourceType::Subtractive, LabSourceType::Fm, LabSourceType::Wavetable}; break;
    case LabVoiceArchitecture::Pad:
        pool = {LabSourceType::Supersaw, LabSourceType::Wavetable, LabSourceType::Additive}; break;
    case LabVoiceArchitecture::Lead:
        pool = {LabSourceType::Supersaw, LabSourceType::Subtractive, LabSourceType::Fm}; break;
    case LabVoiceArchitecture::Bass:
        pool = {LabSourceType::Subtractive, LabSourceType::Fm}; break;
    case LabVoiceArchitecture::Pluck:
        pool = {LabSourceType::Pluck, LabSourceType::Fm}; break;
    case LabVoiceArchitecture::Weird:
        pool = {LabSourceType::Fm, LabSourceType::WestCoast, LabSourceType::Wavetable}; break;
    default:
        pool = {LabSourceType::Subtractive, LabSourceType::Supersaw, LabSourceType::Wavetable}; break;
    }
    std::uniform_int_distribution<size_t> dist(0, pool.size() - 1);
    return pool[dist(rng)];
}

std::vector<std::string> resolveArchitectureFxStages(const LabRecipe& recipe, LabVoiceArchitecture arch, float cNorm)
{
    if (!recipe.explicitFxStageIds.empty())
        return recipe.explicitFxStageIds;

    std::vector<std::string> stages;
    switch (arch) {
    case LabVoiceArchitecture::Keys:
        stages = {"fx.chorus", "fx.plate_reverb"};
        if (cNorm > 0.65f) stages.insert(stages.begin(), "fx.tape_sat");
        break;
    case LabVoiceArchitecture::Pad:
        stages = {"fx.comb_chorus", "fx.shimmer_fdn"};
        break;
    case LabVoiceArchitecture::Lead:
        stages = {"fx.delay", "fx.chorus"};
        break;
    case LabVoiceArchitecture::Bass:
        stages = {"fx.tape_sat", "fx.stereo_enhancer"};
        break;
    case LabVoiceArchitecture::Pluck:
        stages = {"fx.ping_pong_delay", "fx.fdn_reverb"};
        break;
    case LabVoiceArchitecture::Weird:
        stages = {"fx.freq_shifter", "fx.shimmer_fdn"};
        break;
    default:
        stages = {"fx.chorus", "fx.fdn_reverb"};
        break;
    }
    return stages;
}

} // namespace

void buildLabInstrumentGraph(
    PatchDocument& targetDoc,
    const LabRecipe& recipe,
    LabPlannedVoiceAndFx& plan,
    LabSectionRngs& rngs,
    const nodes::NodeRegistry& registry,
    bool isInsideSubgraphOrContainer,
    float originX,
    float originY)
{
    // 1. Choose primary flavour (all selected flavours are blended inside buildVoiceArchitectureChain when blendFlavourTags == true)
    if (!recipe.instrumentFlavourTags.empty()) {
        std::uniform_int_distribution<size_t> fd(0, recipe.instrumentFlavourTags.size() - 1);
        plan.chosenFlavour = recipe.instrumentFlavourTags[fd(rngs.osc)];
    } else {
        const auto& all = LabGenerator::availableInstrumentFlavours();
        std::uniform_int_distribution<size_t> fd(0, std::min<size_t>(5, all.size() - 1));
        plan.chosenFlavour = all[fd(rngs.osc)];
    }

    plan.architecture = resolveVoiceArchitecture(recipe, plan.chosenFlavour);
    plan.source = chooseSourceForFlavour(recipe, plan.architecture, rngs.osc);

    // Voicing, Voices (up to 128!), MonoPriority, Glide
    if (recipe.voicing == LabVoicing::Mono || plan.architecture == LabVoiceArchitecture::Bass || plan.architecture == LabVoiceArchitecture::Lead) {
        plan.mono = (recipe.voicing != LabVoicing::Poly);
    } else {
        plan.mono = false;
    }

    if (plan.mono) {
        plan.voices = 1;
    } else if (recipe.voices != LabVoicesChoice::Auto) {
        plan.voices = std::clamp<uint32_t>(static_cast<uint32_t>(recipe.voices), 1u, core::kMaxPolyVoices);
    } else {
        plan.voices = (plan.architecture == LabVoiceArchitecture::Pad) ? 16u : 8u;
    }

    if (recipe.glide == LabGlideChoice::On) plan.glide = true;
    else if (recipe.glide == LabGlideChoice::Off) plan.glide = false;
    else plan.glide = (plan.architecture == LabVoiceArchitecture::Lead || plan.architecture == LabVoiceArchitecture::Bass);

    plan.generatedTitle = recipe.computeDisplayTitle(plan.chosenFlavour, plan.source);
    const float cNorm = std::clamp(static_cast<float>(recipe.instrumentComplexity) / 100.0f, 0.0f, 1.0f);

    // 2. MIDI In + Poly Module Container + Optional AutoPlay Clock Sequencer (works at Root AND inside subgraphs!)
    const uint64_t midiId = targetDoc.addNode(registry, "core.midi_in", originX + 30.0f, originY + 80.0f, false);
    const uint64_t polyId = targetDoc.addNode(registry, "mod.poly_module", originX + 220.0f, originY + 80.0f, false);
    safeSet(targetDoc, polyId, "voices", static_cast<float>(plan.voices));
    if (plan.mono) {
        const float prio = (plan.architecture == LabVoiceArchitecture::Lead) ? 3.0f : 0.0f;
        safeSet(targetDoc, polyId, "monoPriority", prio);
    }
    safeSet(targetDoc, polyId, "gain", 0.78f);
    if (auto* pn = targetDoc.findNode(polyId)) {
        pn->label = plan.generatedTitle;
        if (!pn->subgraph)
            pn->subgraph = std::make_unique<PatchDocument>();
        pn->subgraph->clear(false);

        auto& voiceDoc = *pn->subgraph;
        const uint64_t vi = voiceDoc.addNode(registry, "poly.voice_info", 40.0f, 60.0f, false);
        const uint64_t pOut = voiceDoc.addNode(registry, "poly.audio_out", 1080.0f, 130.0f, false);
        buildVoiceArchitectureChain(targetDoc, voiceDoc, vi, pOut, recipe, plan, rngs, registry,
                                    isInsideSubgraphOrContainer, originX, originY);
    }
    connectNodes(targetDoc, registry, midiId, "midiOut", core::SignalType::Midi, polyId, "midiIn");

    if (recipe.autoPlayClock && registry.find("seq.master_clock") != nullptr && registry.find("seq.step_seq16") != nullptr) {
        const uint64_t clkId = targetDoc.addNode(registry, "seq.master_clock", originX + 30.0f, originY + 210.0f, false);
        safeSet(targetDoc, clkId, "bpmOrRatio", 118.0f);
        const uint64_t seqId = targetDoc.addNode(registry, "seq.step_seq16", originX + 200.0f, originY + 210.0f, false);
        safeSet(targetDoc, seqId, "steps", 16.0f);
        safeSet(targetDoc, seqId, "rateDiv", 4.0f);
        safeSet(targetDoc, seqId, "rootNote", (plan.architecture == LabVoiceArchitecture::Bass) ? 36.0f : 48.0f);
        connectNodes(targetDoc, registry, clkId, "trigOut", core::SignalType::CV, seqId, "clockIn");
        connectNodes(targetDoc, registry, seqId, "midiOut", core::SignalType::Midi, polyId, "midiIn");
    }

    // 3. Downstream FX chain -> Scope Tap -> Output Sink (Subgraph Out or Root Master Audio Out)
    if (isInsideSubgraphOrContainer) {
        const uint64_t outL = targetDoc.addNode(registry, "sub.out_audio", originX + 860.0f, originY + 60.0f, false);
        const uint64_t outR = targetDoc.addNode(registry, "sub.out_audio", originX + 860.0f, originY + 140.0f, false);
        safeSet(targetDoc, outL, "portIndex", 0.0f);
        safeSet(targetDoc, outR, "portIndex", 1.0f);
        connectNodes(targetDoc, registry, polyId, "outL", core::SignalType::Audio, outL, "in");
        connectNodes(targetDoc, registry, polyId, "outR", core::SignalType::Audio, outR, "in");
        plan.masterOutId = outL;
        return;
    }

    const uint64_t tapId = targetDoc.addNode(registry, "util.scope_tap", originX + 960.0f, originY + 80.0f, false);
    const uint64_t outId = targetDoc.addNode(registry, "core.audio_out", originX + 1140.0f, originY + 80.0f, false);
    safeSet(targetDoc, outId, "gain", 0.85f);
    plan.scopeTapId = tapId;
    plan.masterOutId = outId;

    LabRecipe fxBridge = recipe;
    fxBridge.fxComplexity = std::max(28, recipe.instrumentComplexity);
    if (fxBridge.explicitFxStageIds.empty())
        fxBridge.explicitFxStageIds = resolveArchitectureFxStages(recipe, plan.architecture, cNorm);
    buildLabFxChainGraph(targetDoc, fxBridge, plan, rngs.fx, registry, polyId, tapId, recipe.wrapFxInSubgraph,
                         originX + 430.0f, originY + 60.0f);
    connectAudioPair(targetDoc, registry, tapId, outId);
    plan.panelKnobs.push_back({outId, "core.audio_out", "gain", "Volume", "Master", 0.85f});
}

} // namespace plugit::model::detail
