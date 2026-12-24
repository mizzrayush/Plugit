#include "plugit/model/LabEngine.h"
#include "LabInternal.h"
#include "PatchBuilderHelper.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <map>
#include <unordered_map>
#include <vector>

namespace plugit::model {

namespace {

bool subgraphHasAtLeastTwoAudioIO(const NodeModel& candidate) noexcept
{
    if (!candidate.subgraph) return false;
    if (candidate.typeId == "mod.subgraph" || candidate.typeId == "mod.module")
        return true; // Has stereo audioInL/audioInR + outL/outR
    if (candidate.typeId == "core.macro_group") {
        int inCnt = 0, outCnt = 0;
        for (const auto& sn : candidate.subgraph->nodes()) {
            if (sn.typeId == "sub.in_audio" || sn.typeId == "core.audio_in")
                inCnt += (sn.typeId == "core.audio_in") ? 2 : 1;
            if (sn.typeId == "sub.out_audio" || sn.typeId == "core.audio_out")
                outCnt += (sn.typeId == "core.audio_out") ? 2 : 1;
        }
        return inCnt >= 2 && outCnt >= 2;
    }
    return false;
}

bool isPolyContainerType(std::string_view typeId) noexcept
{
    return typeId == "mod.poly_module" || typeId == "core.poly_container" || typeId == "mod.parallel_module";
}

struct LockedParamKey {
    int depth = 0;
    std::string typeId;
    size_t occurrenceIndex = 0;
    std::string paramId;
    float value = 0.0f;
};

void collectLockedRecursive(const PatchDocument& doc, int depth, std::vector<LockedParamKey>& out,
                          std::map<std::pair<int, std::string>, size_t>& occByDepthType)
{
    for (const auto& n : doc.nodes()) {
        const size_t occ = occByDepthType[{depth, n.typeId}]++;
        for (const auto& lp : n.lockedParams) {
            if (const auto it = n.params.find(lp); it != n.params.end())
                out.push_back({depth, n.typeId, occ, lp, it->second});
        }
    }
    for (const auto& n : doc.nodes()) {
        if (n.subgraph)
            collectLockedRecursive(*n.subgraph, depth + 1, out, occByDepthType);
    }
}

void restoreLockedRecursive(PatchDocument& doc, int depth, const std::vector<LockedParamKey>& saved,
                          std::map<std::pair<int, std::string>, size_t>& occByDepthType)
{
    for (size_t i = 0; i < doc.nodes().size(); ++i) {
        const uint64_t id = doc.nodes()[i].id;
        const std::string t = doc.nodes()[i].typeId;
        const size_t occ = occByDepthType[{depth, t}]++;
        for (const auto& lk : saved) {
            if (lk.depth == depth && lk.typeId == t && lk.occurrenceIndex == occ) {
                doc.setNodeParam(id, lk.paramId, lk.value, false);
                if (!doc.findNode(id)->isParamLocked(lk.paramId))
                    doc.toggleParamLock(id, lk.paramId, false);
            }
        }
    }
    for (size_t i = 0; i < doc.nodes().size(); ++i) {
        const uint64_t id = doc.nodes()[i].id;
        if (auto* mut = doc.findNode(id); mut && mut->subgraph)
            restoreLockedRecursive(*mut->subgraph, depth + 1, saved, occByDepthType);
    }
}

// Preserves boundary ports (sub.in_* / sub.out_* / core.audio_*) inside candidateSub while clearing internal chain
void replaceSubgraphPreservingPorts(
    PatchDocument& candidateSub,
    const LabRecipe& recipe,
    detail::LabPlannedVoiceAndFx& plan,
    std::mt19937& rng,
    const nodes::NodeRegistry& registry)
{
    std::vector<uint64_t> inPorts;
    std::vector<uint64_t> outPorts;
    std::vector<uint64_t> intermediateNodes;

    for (const auto& n : candidateSub.nodes()) {
        if (n.typeId == "sub.in_audio" || n.typeId == "core.audio_in" || n.typeId == "poly.audio_in")
            inPorts.push_back(n.id);
        else if (n.typeId == "sub.out_audio" || n.typeId == "core.audio_out" || n.typeId == "poly.audio_out")
            outPorts.push_back(n.id);
        else if (n.typeId.rfind("sub.in_", 0) != 0 && n.typeId.rfind("sub.out_", 0) != 0)
            intermediateNodes.push_back(n.id);
    }

    // Remove all cables and non-boundary nodes cleanly
    const auto cablesSnap = candidateSub.cables();
    for (const auto& c : cablesSnap)
        candidateSub.removeCable(c.id, false);
    for (uint64_t nid : intermediateNodes)
        candidateSub.removeNode(nid, false);

    if (inPorts.empty())
        inPorts.push_back(candidateSub.addNode(registry, "core.audio_in", 40.0f, 100.0f, false));
    if (outPorts.empty())
        outPorts.push_back(candidateSub.addNode(registry, "core.audio_out", 980.0f, 100.0f, false));

    uint64_t entrySrc = inPorts.front();
    if (inPorts.size() >= 2 && candidateSub.findNode(inPorts[0])->typeId == "sub.in_audio") {
        // Combine 2 mono sub.in_audio into a stereo chorus/tilt bridge cleanly
        const uint64_t tilt = candidateSub.addNode(registry, "flt.tilt_eq", 160.0f, 100.0f, false);
        detail::connectNodes(candidateSub, registry, inPorts[0], "out", core::SignalType::Audio, tilt, "inL");
        detail::connectNodes(candidateSub, registry, inPorts[1], "out", core::SignalType::Audio, tilt, "inR");
        entrySrc = tilt;
    }

    uint64_t exitSink = outPorts.front();
    uint64_t stereoBridge = exitSink;
    if (outPorts.size() >= 2 && candidateSub.findNode(outPorts[0])->typeId == "sub.out_audio") {
        stereoBridge = candidateSub.addNode(registry, "util.scope_tap", 820.0f, 100.0f, false);
        detail::connectNodes(candidateSub, registry, stereoBridge, "outL", core::SignalType::Audio, outPorts[0], "in");
        detail::connectNodes(candidateSub, registry, stereoBridge, "outR", core::SignalType::Audio, outPorts[1], "in");
    }

    if (recipe.mode == LabMode::FxChain || recipe.mode == LabMode::Mastering) {
        LabRecipe fxR = recipe;
        fxR.mode = LabMode::FxChain;
        detail::buildLabFxChainGraph(candidateSub, fxR, plan, rng, registry, entrySrc, stereoBridge, false, 280.0f, 100.0f);
    } else {
        LabSectionSeeds tmpSeeds{};
        auto subRngs = detail::makeSectionRngs(plan.seedUsed != 0 ? plan.seedUsed : 1u, recipe, tmpSeeds);
        if (recipe.mode == LabMode::DrumKit)
            detail::buildLabDrumKitGraph(candidateSub, recipe, plan, subRngs, registry, true, 180.0f, 80.0f);
        else if (recipe.mode == LabMode::Granular)
            detail::buildLabGranularGraph(candidateSub, recipe, plan, subRngs, registry, true, 180.0f, 80.0f);
        else if (recipe.mode == LabMode::ZdfPhysical)
            detail::buildLabZdfPhysicalGraph(candidateSub, recipe, plan, subRngs, registry, true, 180.0f, 80.0f);
        else
            detail::buildLabInstrumentGraph(candidateSub, recipe, plan, subRngs, registry, false, 180.0f, 80.0f);
    }
}

struct SavedPanelStyleSnapshot {
    bool valid = false;
    SceneSkinPreset skin = SceneSkinPreset::ObsidianCyan;
    std::string layoutStyle{"boxed_rack"};
    uint32_t backgroundColor = 0xff0d121au;
    uint32_t accentColor = 0xff22d3eeu;
    uint32_t plateColor = 0xa8121926u;
    uint32_t textColor = 0xffe6edf3u;
    uint32_t knobsColor = 0xff38bdf8u;
    bool hasWoodCheeks = false;
    bool gpuShaderEnabled = true;
    std::string shaderPresetId{"obsidian_grid"};
    bool useWebViewUi = false;
    std::string webUiHtml;
    std::string webUiCss;
    std::string webUiJs;
    std::string knobStyle{"standard"};
    std::string meterStyle{"bar"};
};

SavedPanelStyleSnapshot capturePanelStyle(const SceneModel& sc)
{
    return SavedPanelStyleSnapshot{
        true, sc.skin, sc.layoutStyle, sc.backgroundColor, sc.accentColor,
        sc.plateColor, sc.textColor, sc.knobsColor, sc.hasWoodCheeks,
        sc.gpuShaderEnabled, sc.shaderPresetId, sc.useWebViewUi,
        sc.webUiHtml, sc.webUiCss, sc.webUiJs, sc.knobStyle, sc.meterStyle
    };
}

void restorePanelStyle(SceneModel& sc, const SavedPanelStyleSnapshot& snap)
{
    if (!snap.valid) return;
    sc.skin = snap.skin;
    sc.layoutStyle = snap.layoutStyle;
    sc.backgroundColor = snap.backgroundColor;
    sc.accentColor = snap.accentColor;
    sc.plateColor = snap.plateColor;
    sc.textColor = snap.textColor;
    sc.knobsColor = snap.knobsColor;
    sc.hasWoodCheeks = snap.hasWoodCheeks;
    sc.gpuShaderEnabled = snap.gpuShaderEnabled;
    sc.shaderPresetId = snap.shaderPresetId;
    sc.useWebViewUi = snap.useWebViewUi;
    sc.webUiHtml = snap.webUiHtml;
    sc.webUiCss = snap.webUiCss;
    sc.webUiJs = snap.webUiJs;
    sc.knobStyle = snap.knobStyle;
    sc.meterStyle = snap.meterStyle;
}

uint32_t advanceLabSeed(uint32_t s) noexcept
{
    const uint32_t base = (s == 0u) ? 48271u : s;
    return ((base ^ 0x9E3779B1u) * 1664525u + 1013904223u) % 999998u + 1u;
}

} // namespace

LabGenerationSummary LabGenerator::generate(
    PatchDocument& rootDoc,
    PatchDocument* activeContainerDoc,
    uint64_t activeContainerNodeId,
    const LabRecipe& rawRecipe,
    const nodes::NodeRegistry& registry,
    bool recordUndo)
{
    LabRecipe recipe = rawRecipe;
    if (recipe.createNewPatch && recipe.replaceSelectedSubgraph)
        recipe.replaceSelectedSubgraph = false;

    const std::string targetDesc = describeTargetDestination(recipe, rootDoc, activeContainerDoc, activeContainerNodeId);

    const SavedPanelStyleSnapshot lockedPanelSnap =
        recipe.sectionLocks.lockPanel ? capturePanelStyle(rootDoc.scene()) : SavedPanelStyleSnapshot{};

    PatchDocument workingRoot;
    workingRoot.fromJson(rootDoc.toJson(), registry);

    PatchDocument* editTarget = &workingRoot;
    uint64_t resolvedContainerId = 0;
    if (activeContainerNodeId != 0) {
        if (auto* cn = workingRoot.findNodeRecursive(activeContainerNodeId); cn && cn->subgraph) {
            editTarget = cn->subgraph.get();
            resolvedContainerId = activeContainerNodeId;
        }
    }

    static std::atomic<uint64_t> sAutoSeedSeq{1};
    const uint32_t baseSeed = (recipe.seed != 0)
        ? recipe.seed
        : static_cast<uint32_t>((
              static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count())
              ^ (sAutoSeedSeq.fetch_add(1, std::memory_order_relaxed) * 2654435761ull)
              ^ reinterpret_cast<uint64_t>(&rootDoc))
              % 999998ull + 1ull);

    const bool isInPlace = (!recipe.createNewPatch || recipe.replaceSelectedSubgraph);
    std::vector<LockedParamKey> lockedParams;
    std::map<std::pair<int, std::string>, size_t> capOcc;
    collectLockedRecursive(*editTarget, 0, lockedParams, capOcc);

    auto runAttempt = [&](uint32_t seedCandidate, detail::LabPlannedVoiceAndFx& planOut, bool& usedFallback) -> AudioSanityResult {
        planOut = detail::LabPlannedVoiceAndFx{};
        planOut.seedUsed = seedCandidate;
        detail::LabSectionRngs rngs = detail::makeSectionRngs(seedCandidate, recipe, planOut.sectionSeedsUsed);
        usedFallback = false;

        if (recipe.replaceSelectedSubgraph) {
            NodeModel* candidateSub = nullptr;
            if (recipe.selectedSubgraphNodeId != 0)
                candidateSub = workingRoot.findNodeRecursive(recipe.selectedSubgraphNodeId);
            if ((!candidateSub || !subgraphHasAtLeastTwoAudioIO(*candidateSub)) && activeContainerNodeId != 0) {
                if (auto* activeNode = workingRoot.findNodeRecursive(activeContainerNodeId);
                    activeNode && subgraphHasAtLeastTwoAudioIO(*activeNode))
                    candidateSub = activeNode;
            }
            if (candidateSub && candidateSub->subgraph && subgraphHasAtLeastTwoAudioIO(*candidateSub)) {
                replaceSubgraphPreservingPorts(*candidateSub->subgraph, recipe, planOut, rngs.fx, registry);
                PatchDocument::syncMacroGroupPorts(*candidateSub);
                planOut.fxSubgraphId = candidateSub->id;
                planOut.generatedTitle = recipe.computeDisplayTitle(
                    recipe.fxTags.empty() ? "Subgraph" : recipe.fxTags.front(), LabSourceType::Auto);
                detail::populateLabFrontPanel(workingRoot, recipe, planOut, rngs.panel, registry, false, false);
                if (recipe.sectionLocks.lockPanel)
                    restorePanelStyle(workingRoot.scene(), lockedPanelSnap);
                return PatchValidator::runAudioSanityCheck(workingRoot, registry);
            }
            if (recipe.wrapFxInSubgraph) {
                usedFallback = true;
                detail::buildLabFxChainGraph(*editTarget, recipe, planOut, rngs.fx, registry, 0, 0, true, 120.0f, 100.0f);
                planOut.generatedTitle = recipe.computeDisplayTitle("Wrapped", LabSourceType::Auto);
                detail::populateLabFrontPanel(workingRoot, recipe, planOut, rngs.panel, registry, false, false);
                if (recipe.sectionLocks.lockPanel)
                    restorePanelStyle(workingRoot.scene(), lockedPanelSnap);
                return PatchValidator::runAudioSanityCheck(workingRoot, registry);
            }
        }

        const NodeModel* containerMeta = (resolvedContainerId != 0) ? workingRoot.findNodeRecursive(resolvedContainerId) : nullptr;
        const bool inPoly = (containerMeta != nullptr && isPolyContainerType(containerMeta->typeId));
        const bool insideSubgraph = (resolvedContainerId != 0);

        if (recipe.createNewPatch) {
            editTarget->clear(false);
            if (!insideSubgraph) {
                const bool isEffect = (recipe.mode == LabMode::FxChain || recipe.mode == LabMode::Mastering);
                editTarget->meta().pluginRole = isEffect ? "Effect" : "Instrument";
            }
        }

        float ox = 0.0f, oy = 0.0f;
        uint64_t existingOutId = 0;
        if (!recipe.createNewPatch) {
            float maxY = 0.0f;
            for (const auto& n : editTarget->nodes()) {
                maxY = std::max(maxY, n.y);
                if (n.typeId == "core.audio_out") existingOutId = n.id;
            }
            oy = editTarget->nodes().empty() ? 0.0f : (maxY + 240.0f);
        }

        if (inPoly && (recipe.mode == LabMode::FxChain || recipe.mode == LabMode::Mastering)) {
            const uint64_t pIn = editTarget->addNode(registry, "poly.audio_in", 40.0f, oy + 100.0f, false);
            const uint64_t pOut = editTarget->addNode(registry, "poly.audio_out", 980.0f, oy + 100.0f, false);
            detail::buildLabFxChainGraph(*editTarget, recipe, planOut, rngs.fx, registry, pIn, pOut, false, 240.0f, oy + 100.0f);
            planOut.generatedTitle = recipe.computeDisplayTitle("Poly FX", LabSourceType::Auto);
        } else if (inPoly && recipe.mode == LabMode::Instrument) {
            const uint64_t vi = editTarget->addNode(registry, "poly.voice_info", 40.0f, oy + 60.0f, false);
            const uint64_t pOut = editTarget->addNode(registry, "poly.audio_out", 1040.0f, oy + 120.0f, false);
            detail::buildVoiceArchitectureChain(workingRoot, *editTarget, vi, pOut, recipe, planOut, rngs, registry, false, 0.0f, oy);
            planOut.generatedTitle = recipe.computeDisplayTitle("Voice", recipe.source);
        } else {
            switch (recipe.mode) {
            case LabMode::FxChain: {
                const uint64_t subIn = insideSubgraph ? editTarget->addNode(registry, "core.audio_in", 40.0f, oy + 100.0f, false) : 0;
                detail::buildLabFxChainGraph(*editTarget, recipe, planOut, rngs.fx, registry, subIn, 0, recipe.wrapFxInSubgraph, 200.0f, oy + 100.0f);
                planOut.generatedTitle = recipe.computeDisplayTitle(
                    recipe.fxTags.empty() ? "Tone+Space" : recipe.fxTags.front(), LabSourceType::Auto);
                break;
            }
            case LabMode::DrumKit:
                detail::buildLabDrumKitGraph(*editTarget, recipe, planOut, rngs, registry, insideSubgraph, ox, oy);
                break;
            case LabMode::MidiFx:
                detail::buildLabMidiFxGraph(*editTarget, recipe, planOut, rngs, registry, insideSubgraph, ox, oy);
                break;
            case LabMode::Granular:
                detail::buildLabGranularGraph(*editTarget, recipe, planOut, rngs, registry, insideSubgraph, ox, oy);
                break;
            case LabMode::Mastering:
                detail::buildLabMasteringGraph(*editTarget, recipe, planOut, rngs, registry, insideSubgraph, ox, oy);
                break;
            case LabMode::ZdfPhysical:
                detail::buildLabZdfPhysicalGraph(*editTarget, recipe, planOut, rngs, registry, insideSubgraph, ox, oy);
                break;
            case LabMode::Instrument:
            default:
                detail::buildLabInstrumentGraph(*editTarget, recipe, planOut, rngs, registry, insideSubgraph, ox, oy);
                break;
            }
        }

        // If appending to existing patch with existing core.audio_out: sum both audio outputs into the single master core.audio_out!
        if (!recipe.createNewPatch && existingOutId != 0 && planOut.masterOutId != 0 && planOut.masterOutId != existingOutId
            && registry.find("util.mixer4") != nullptr) {
            uint64_t newUpstream = 0;
            for (const auto& c : editTarget->cables()) {
                if (c.dstNodeId == planOut.masterOutId && c.signalType == core::SignalType::Audio) {
                    newUpstream = c.srcNodeId;
                    break;
                }
            }
            if (newUpstream != 0) {
                editTarget->removeNode(planOut.masterOutId, false);
                const uint64_t sumL = editTarget->addNode(registry, "util.mixer4", ox + 1020.0f, oy + 40.0f, false);
                const uint64_t sumR = editTarget->addNode(registry, "util.mixer4", ox + 1020.0f, oy + 160.0f, false);
                const auto oldCables = editTarget->cables();
                for (const auto& oc : oldCables) {
                    if (oc.dstNodeId == existingOutId && oc.signalType == core::SignalType::Audio) {
                        const uint32_t dp = oc.dstPort;
                        editTarget->removeCable(oc.id, false);
                        detail::connectNodes(*editTarget, registry, oc.srcNodeId, "", core::SignalType::Audio,
                                             (dp == 1) ? sumR : sumL, "in1", oc.srcPort, 0);
                    }
                }
                detail::connectNodes(*editTarget, registry, newUpstream, "", core::SignalType::Audio, sumL, "in2", 0, 0);
                detail::connectNodes(*editTarget, registry, newUpstream, "", core::SignalType::Audio, sumR, "in2", 1, 0);
                detail::connectNodes(*editTarget, registry, sumL, "out", core::SignalType::Audio, existingOutId, "inL", 0, 0);
                detail::connectNodes(*editTarget, registry, sumR, "out", core::SignalType::Audio, existingOutId, "inR", 0, 1);
                planOut.masterOutId = existingOutId;
            }
        }

        // Restore locked params BEFORE Front Panel binding so sliders reflect locked values!
        if (!lockedParams.empty()) {
            std::map<std::pair<int, std::string>, size_t> resOcc;
            restoreLockedRecursive(*editTarget, 0, lockedParams, resOcc);
        }

        if (!insideSubgraph) {
            workingRoot.meta().name = planOut.generatedTitle;
            if (recipe.generateFrontPanel) {
                detail::populateLabFrontPanel(workingRoot, recipe, planOut, rngs.panel, registry, false, !recipe.createNewPatch);
                if (recipe.sectionLocks.lockPanel)
                    restorePanelStyle(workingRoot.scene(), lockedPanelSnap);
            }
        }

        return PatchValidator::runAudioSanityCheck(workingRoot, registry);
    };

    detail::LabPlannedVoiceAndFx plan;
    bool usedFallback = false;
    AudioSanityResult sanity = runAttempt(baseSeed, plan, usedFallback);

    bool retried = false;
    if (!(sanity.compiledOk && sanity.finiteOutput && sanity.withinBounds && sanity.nonSilent)) {
        workingRoot.fromJson(rootDoc.toJson(), registry);
        if (activeContainerNodeId != 0) {
            if (auto* cn = workingRoot.findNodeRecursive(activeContainerNodeId); cn && cn->subgraph)
                editTarget = cn->subgraph.get();
        } else {
            editTarget = &workingRoot;
        }
        sanity = runAttempt(baseSeed + 7919u, plan, usedFallback);
        retried = true;
    }

    (void)isInPlace;
    const std::string archLabel = (!plan.chosenFlavour.empty()) ? plan.chosenFlavour
        : (recipe.mode == LabMode::FxChain ? "FX" : "Synth");
    const std::string undoDesc = "Lab: Generate " + archLabel + " (Complexity "
        + std::to_string(recipe.mode == LabMode::Instrument ? recipe.instrumentComplexity : recipe.fxComplexity) + ")";

    if (recordUndo)
        rootDoc.commitHistoryCheckpoint(undoDesc);
    rootDoc.fromJson(workingRoot.toJson(), registry);

    LabGenerationSummary summary;
    summary.success = sanity.compiledOk && sanity.finiteOutput && sanity.withinBounds && sanity.nonSilent;
    summary.usedSanityRetry = retried;
    summary.seedUsed = plan.seedUsed;
    summary.sectionSeedsUsed = plan.sectionSeedsUsed;
    summary.generatedName = plan.generatedTitle;
    summary.targetCaption = usedFallback ? "Target: Fallback Wrapped FX Subgraph" : targetDesc;
    summary.undoLabel = undoDesc;
    summary.chosenFlavour = plan.chosenFlavour;
    summary.resolvedArchitecture = plan.architecture;
    summary.resolvedSource = plan.source;
    summary.resolvedVoices = plan.voices;
    summary.resolvedGlide = plan.glide;
    summary.nodesCreated = rootDoc.nodes().size();
    summary.cablesCreated = rootDoc.cables().size();
    for (const auto& w : rootDoc.scene().widgets)
        if (w.binding.dawSlotIndex >= 0) ++summary.dawExposedKnobs;
    summary.sanity = sanity;
    summary.diagnostic = summary.success ? "Audio Sanity Gate PASS (256 samples finite, non-silent & bounded)"
                                         : ("Audio Sanity Warning: " + sanity.compileError);
    return summary;
}

LabGenerationSummary LabGenerator::rerollSection(
    PatchDocument& rootDoc,
    PatchDocument* activeContainerDoc,
    uint64_t activeContainerNodeId,
    LabRecipe& inOutRecipe,
    LabSectionTarget target,
    const nodes::NodeRegistry& registry,
    bool recordUndo)
{
    const uint32_t baseSeed = (inOutRecipe.seed != 0u) ? inOutRecipe.seed : 48271u;
    inOutRecipe.seed = baseSeed;
    inOutRecipe.sectionSeeds = detail::resolveSectionSeeds(baseSeed, inOutRecipe);

    const char* sectionName = "Section";
    switch (target) {
    case LabSectionTarget::Osc:
        inOutRecipe.sectionSeeds.oscSeed = advanceLabSeed(inOutRecipe.sectionSeeds.oscSeed);
        sectionName = "Osc";
        break;
    case LabSectionTarget::Filter:
        inOutRecipe.sectionSeeds.filterSeed = advanceLabSeed(inOutRecipe.sectionSeeds.filterSeed);
        sectionName = "Filter";
        break;
    case LabSectionTarget::Env:
        inOutRecipe.sectionSeeds.envSeed = advanceLabSeed(inOutRecipe.sectionSeeds.envSeed);
        sectionName = "Env";
        break;
    case LabSectionTarget::Mod:
        inOutRecipe.sectionSeeds.modSeed = advanceLabSeed(inOutRecipe.sectionSeeds.modSeed);
        sectionName = "Mod";
        break;
    case LabSectionTarget::Fx:
        inOutRecipe.sectionSeeds.fxSeed = advanceLabSeed(inOutRecipe.sectionSeeds.fxSeed);
        sectionName = "FX";
        break;
    case LabSectionTarget::Panel: {
        inOutRecipe.sectionSeeds.panelSeed = advanceLabSeed(inOutRecipe.sectionSeeds.panelSeed);
        auto sum = regenerateFrontPanelOnly(rootDoc, inOutRecipe, registry, recordUndo);
        sum.seedUsed = baseSeed;
        sum.sectionSeedsUsed = inOutRecipe.sectionSeeds;
        sum.undoLabel = "Lab: Re-roll Panel";
        return sum;
    }
    }

    auto sum = generate(rootDoc, activeContainerDoc, activeContainerNodeId, inOutRecipe, registry, recordUndo);
    sum.undoLabel = std::string("Lab: Re-roll ") + sectionName;
    return sum;
}

LabGenerationSummary LabGenerator::regenerateFrontPanelOnly(
    PatchDocument& doc,
    const LabRecipe& recipe,
    const nodes::NodeRegistry& registry,
    bool recordUndo)
{
    if (recordUndo)
        doc.commitHistoryCheckpoint("Lab: Regenerate Front Panel");

    detail::LabPlannedVoiceAndFx plan;
    plan.generatedTitle = doc.name().empty() ? "Lab Studio Panel" : doc.name();
    for (const auto& n : doc.nodes()) {
        if (n.typeId == "util.scope_tap") plan.scopeTapId = n.id;
        if (n.typeId == "core.audio_out") plan.masterOutId = n.id;
        if (n.typeId == "flt.dynamic_eq_24") { plan.hasDynamicEq = true; plan.dynamicEqId = n.id; }
    }

    const uint32_t panelSeed = (recipe.sectionSeeds.panelSeed != 0u)
        ? recipe.sectionSeeds.panelSeed
        : (recipe.seed != 0u ? recipe.seed : 424242u);
    std::mt19937 rng(panelSeed);
    detail::populateLabFrontPanel(doc, recipe, plan, rng, registry, true, false);

    LabGenerationSummary s;
    s.sanity = PatchValidator::runAudioSanityCheck(doc, registry);
    s.success = doc.nodes().empty()
        ? s.sanity.compiledOk
        : (s.sanity.compiledOk && s.sanity.finiteOutput && s.sanity.withinBounds && s.sanity.nonSilent);
    s.seedUsed = recipe.seed != 0u ? recipe.seed : panelSeed;
    s.sectionSeedsUsed = detail::resolveSectionSeeds(s.seedUsed, recipe);
    s.generatedName = plan.generatedTitle;
    s.undoLabel = "Lab: Regenerate Front Panel";
    for (const auto& w : doc.scene().widgets)
        if (w.binding.dawSlotIndex >= 0) ++s.dawExposedKnobs;
    return s;
}

} // namespace plugit::model
