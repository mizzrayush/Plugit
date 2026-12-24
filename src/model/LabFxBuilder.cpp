#include "LabInternal.h"
#include "PatchBuilderHelper.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <unordered_set>

namespace plugit::model::detail {

namespace {

void safeSetFx(PatchDocument& doc, uint64_t nodeId, const std::string& paramId, float val)
{
    if (const auto* n = doc.findNode(nodeId)) {
        if (n->isParamLocked(paramId))
            return;
    }
    doc.setNodeParam(nodeId, paramId, val, false);
}

struct FxStageMeta {
    std::string tag;
    std::string typeId;
    std::string label;
    std::string p1;
    float p1Min;
    float p1Max;
    std::string p2;
    float p2Val;
};

// Complete 20+ stage catalog covering all Doc 09 FX Archetypes & Combinable Stages
const std::vector<FxStageMeta>& fullFxCatalog()
{
    static const std::vector<FxStageMeta> kCatalog = {
        {"Tone",      "flt.tilt_eq",          "Tilt EQ",     "tiltDb",    -3.0f, 4.5f,   "pivotHz",   950.0f},
        {"Tone",      "flt.svf",              "Filter",      "cutoffHz",  850.0f, 5200.0f,"resonance", 0.30f},
        {"Drive",     "fx.tape_sat",          "Tape Sat",    "drive",     1.4f,  4.2f,   "mix",       0.78f},
        {"Drive",     "fx.waveshaper_curve",  "Drive",       "drive",     1.6f,  5.5f,   "mix",       0.68f},
        {"Drive",     "fx.bitcrusher_pro",    "Bitcrush",    "bits",      6.0f,  14.0f,  "mix",       0.65f},
        {"Drive",     "fx.wavefolder_pro",    "Fold",        "folds",     1.8f,  4.6f,   "mix",       0.62f},
        {"Motion",    "fx.chorus",            "Chorus",      "rateHz",    0.35f, 2.2f,   "mix",       0.48f},
        {"Motion",    "fx.comb_chorus",       "Unison",      "rateHz",    0.3f,  1.5f,   "mix",       0.52f},
        {"Motion",    "fx.phaser_allpass",    "Phaser",      "rateHz",    0.25f, 1.8f,   "mix",       0.50f},
        {"Motion",    "fx.flanger",           "Flanger",     "rateHz",    0.2f,  1.2f,   "mix",       0.45f},
        {"Motion",    "fx.tremolo",           "Tremolo",     "rateHz",    2.2f,  7.5f,   "depth",     0.60f},
        {"Motion",    "fx.rotary_speaker",    "Vibrato",     "speed",     0.35f, 0.85f,  "doppler",   0.65f},
        {"Weird",     "fx.tape_damage",       "Tape Damage", "damage",    0.22f, 0.60f,  "wow",       0.38f},
        {"Transform", "fx.freq_shifter",      "Freq Shift",  "shiftHz",  -28.0f, 45.0f,  "mix",       0.46f},
        {"Transform", "fx.pitch_shifter_pro", "Pitch Shift", "paramA",    0.5f,  1.5f,   "mix",       0.50f},
        {"Transform", "flt.formant_vowel",    "Formant",     "vowel",     0.5f,  3.5f,   "mix",       0.60f},
        {"Space",     "fx.ping_pong_delay",   "Echo",        "timeMs",    180.0f,460.0f, "mix",       0.35f},
        {"Space",     "fx.delay",             "Delay",       "timeMs",    160.0f,420.0f, "mix",       0.34f},
        {"Space",     "fx.tape_echo",         "Tape Echo",   "timeMs",    150.0f,290.0f, "mix",       0.34f},
        {"Space",     "fx.plate_reverb",      "Plate Verb",  "size",      0.45f, 0.85f,  "mix",       0.32f},
        {"Space",     "fx.fdn_reverb",        "Reverb",      "size",      0.50f, 0.90f,  "mix",       0.32f},
        {"Space",     "fx.shimmer_fdn",       "Shimmer",     "size",      0.58f, 0.94f,  "mix",       0.36f},
        {"Dynamics",  "fx.compressor",        "Compressor",  "threshDb", -24.0f,-10.0f,  "ratio",     3.5f},
        {"Dynamics",  "fx.ott_multiband",     "OTT",         "depth",     0.32f, 0.72f,  "time",      1.0f},
        {"Dynamics",  "fx.transient_shaper",  "Transient",   "attack",    0.15f, 0.55f,  "sustain",  -0.1f},
        {"Space",     "fx.stereo_enhancer",   "Stereo Width","delayMs",   5.0f,  14.0f,  "amount",    0.55f},
        {"Dynamics",  "sys.safety_limiter",   "Limiter",     "level",     0.88f, 0.96f,  "paramA",    440.0f}
    };
    return kCatalog;
}

// Wires prevOut -> stageNode safely respecting mono/sidechain/shift pin layouts!
void connectAudioIntoFxStage(
    PatchDocument& doc, const nodes::NodeRegistry& reg,
    uint64_t srcId, uint64_t dstId, const std::string& dstType)
{
    const auto* srcNode = doc.findNode(srcId);
    if (!srcNode) return;
    if (dstType == "fx.compressor" || dstType == "fx.phaser" || dstType == "fx.flanger"
        || dstType == "flt.svf" || dstType == "flt.formant_vowel") {
        // Mono single input (NEVER wire Right channel into fx.compressor sidechain!)
        const int s0 = findNthPortBySignal(reg, srcNode->typeId, core::SignalType::Audio, true, 0);
        const int d0 = findNthPortBySignal(reg, dstType, core::SignalType::Audio, false, 0);
        if (s0 >= 0 && d0 >= 0)
            doc.addCable(core::SignalType::Audio, srcId, static_cast<uint32_t>(s0), dstId, static_cast<uint32_t>(d0), false);
        return;
    }
    if (dstType == "fx.comb_chorus") {
        connectNodes(doc, reg, srcId, "", core::SignalType::Audio, dstId, "in", 0, 0);
        return;
    }
    connectAudioPair(doc, reg, srcId, dstId);
}

void connectFxStageToAudioSink(
    PatchDocument& doc, const nodes::NodeRegistry& reg,
    uint64_t srcFxId, uint64_t dstId, uint32_t dstInNthL, uint32_t dstInNthR)
{
    const auto* sn = doc.findNode(srcFxId);
    const auto* dn = doc.findNode(dstId);
    if (!sn || !dn) return;
    const uint32_t numOut = countPortsBySignal(reg, sn->typeId, core::SignalType::Audio, true);
    const int pSrc0 = findNthPortBySignal(reg, sn->typeId, core::SignalType::Audio, true, 0);
    const int pSrc1 = findNthPortBySignal(reg, sn->typeId, core::SignalType::Audio, true, (numOut >= 2) ? 1u : 0u);
    const int pDstL = findNthPortBySignal(reg, dn->typeId, core::SignalType::Audio, false, dstInNthL);
    const int pDstR = findNthPortBySignal(reg, dn->typeId, core::SignalType::Audio, false, dstInNthR);
    if (pSrc0 >= 0 && pDstL >= 0)
        doc.addCable(core::SignalType::Audio, srcFxId, static_cast<uint32_t>(pSrc0), dstId, static_cast<uint32_t>(pDstL), false);
    if (pSrc1 >= 0 && pDstR >= 0 && pDstR != pDstL)
        doc.addCable(core::SignalType::Audio, srcFxId, static_cast<uint32_t>(pSrc1), dstId, static_cast<uint32_t>(pDstR), false);
}

} // namespace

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
    float originY)
{
    std::uniform_real_distribution<float> uf(0.0f, 1.0f);
    std::vector<std::string> tags = recipe.fxTags;
    if (tags.empty())
        tags = {"Tone", "Space"};
    plan.resolvedFxTags = tags;

    const float cNorm = std::clamp(static_cast<float>(recipe.fxComplexity) / 100.0f, 0.0f, 1.0f);
    const float crNorm = std::clamp(static_cast<float>(recipe.creativity) / 100.0f, 0.0f, 1.0f);
    const size_t desiredCount = std::clamp<size_t>(1 + static_cast<size_t>(cNorm * 4.5f), 2, 5);

    std::vector<FxStageMeta> chosen;
    std::unordered_set<std::string> usedIds;

    // 1. Honor explicit FX stage types first (from Presets / Voice Architectures / Assist)
    for (const auto& expType : recipe.explicitFxStageIds) {
        for (const auto& st : fullFxCatalog()) {
            if (st.typeId == expType && registry.find(st.typeId) != nullptr && usedIds.insert(st.typeId).second) {
                chosen.push_back(st);
                break;
            }
        }
    }
    const size_t explicitInsertedCount = chosen.size();

    // 2. Randomize within matched tag candidates instead of hitting break on first match!
    for (const auto& t : tags) {
        std::vector<FxStageMeta> cands;
        for (const auto& st : fullFxCatalog()) {
            if (st.tag == t && registry.find(st.typeId) != nullptr && usedIds.find(st.typeId) == usedIds.end())
                cands.push_back(st);
        }
        if (!cands.empty()) {
            std::uniform_int_distribution<size_t> cd(0, cands.size() - 1);
            const auto& pick = cands[cd(rng)];
            usedIds.insert(pick.typeId);
            chosen.push_back(pick);
        }
    }

    // 3. Creativity bonus stage when creativity is high
    if (crNorm >= 0.75f && chosen.size() < 5) {
        for (const auto& st : fullFxCatalog()) {
            if ((st.tag == "Weird" || st.tag == "Transform") && registry.find(st.typeId) != nullptr
                && usedIds.insert(st.typeId).second) {
                chosen.push_back(st);
                break;
            }
        }
    }

    while (chosen.size() < desiredCount) {
        std::vector<FxStageMeta> cands;
        for (const auto& st : fullFxCatalog()) {
            if (registry.find(st.typeId) != nullptr && usedIds.find(st.typeId) == usedIds.end())
                cands.push_back(st);
        }
        if (cands.empty()) break;
        std::uniform_int_distribution<size_t> cd(0, cands.size() - 1);
        chosen.push_back(cands[cd(rng)]);
        usedIds.insert(chosen.back().typeId);
    }

    // Order auto-selected FX stages canonically (Tone -> Drive -> Dynamics -> Motion -> Transform/Weird -> Space -> Limiter)
    // so upward dynamics (e.g. OTT) never pump decaying reverb/delay tails.
    auto stageOrderRank = [](const FxStageMeta& st) noexcept -> int {
        if (st.typeId == "sys.safety_limiter") return 6;
        if (st.tag == "Tone")      return 0;
        if (st.tag == "Drive")     return 1;
        if (st.tag == "Dynamics")  return 2;
        if (st.tag == "Motion")    return 3;
        if (st.tag == "Transform" || st.tag == "Weird") return 4;
        if (st.tag == "Space")     return 5;
        return 5;
    };
    if (explicitInsertedCount <= 1) {
        std::stable_sort(chosen.begin(), chosen.end(),
                         [&](const FxStageMeta& a, const FxStageMeta& b) {
                             return stageOrderRank(a) < stageOrderRank(b);
                         });
    } else if (explicitInsertedCount < chosen.size()) {
        std::stable_sort(chosen.begin() + static_cast<std::ptrdiff_t>(explicitInsertedCount), chosen.end(),
                         [&](const FxStageMeta& a, const FxStageMeta& b) {
                             return stageOrderRank(a) < stageOrderRank(b);
                         });
    }

    // Subgraph Wrapping (6.69)
    PatchDocument* fxDocPtr = &targetDoc;
    uint64_t wrapSubId = 0;
    uint64_t drySrc = optionalUpstreamSrcNodeId;
    uint64_t dst = optionalDownstreamDstNodeId;
    float cx = originX;
    float sy = originY;

    if (forceWrapSubgraph) {
        wrapSubId = targetDoc.addNode(registry, "mod.subgraph", originX, originY, false);
        plan.fxSubgraphId = wrapSubId;
        if (auto* sn = targetDoc.findNode(wrapSubId)) {
            sn->label = "FX Subgraph Rack";
            if (!sn->subgraph)
                sn->subgraph = std::make_unique<PatchDocument>();
            sn->subgraph->clear(false);
            fxDocPtr = sn->subgraph.get();
            drySrc = fxDocPtr->addNode(registry, "core.audio_in", 40.0f, 100.0f, false);
            dst = fxDocPtr->addNode(registry, "core.audio_out", 960.0f, 100.0f, false);
            cx = 240.0f;
            sy = 100.0f;
        }
        if (optionalUpstreamSrcNodeId != 0) {
            connectAudioPair(targetDoc, registry, optionalUpstreamSrcNodeId, wrapSubId);
        } else if (recipe.mode == LabMode::FxChain) {
            const uint64_t rootIn = targetDoc.addNode(registry, "core.audio_in", originX - 180.0f, originY, false);
            connectAudioPair(targetDoc, registry, rootIn, wrapSubId);
        }

        if (optionalDownstreamDstNodeId != 0) {
            connectAudioPair(targetDoc, registry, wrapSubId, optionalDownstreamDstNodeId);
        } else if (recipe.mode == LabMode::FxChain) {
            const uint64_t tap = targetDoc.addNode(registry, "util.scope_tap", originX + 240.0f, originY, false);
            const uint64_t out = targetDoc.addNode(registry, "core.audio_out", originX + 420.0f, originY, false);
            safeSetFx(targetDoc, out, "gain", 0.85f);
            connectAudioPair(targetDoc, registry, wrapSubId, tap);
            connectAudioPair(targetDoc, registry, tap, out);
            plan.scopeTapId = tap;
            plan.masterOutId = out;
            plan.panelKnobs.push_back({out, "core.audio_out", "gain", "Output", "Master", 0.85f});
        }
    }

    PatchDocument& doc = *fxDocPtr;
    if (drySrc == 0)
        drySrc = doc.addNode(registry, "core.audio_in", cx - 180.0f, sy, false);
    if (dst == 0 && recipe.mode == LabMode::FxChain) {
        const uint64_t tap = doc.addNode(registry, "util.scope_tap", cx + static_cast<float>(chosen.size()) * 210.0f + 160.0f, sy, false);
        const uint64_t out = doc.addNode(registry, "core.audio_out", cx + static_cast<float>(chosen.size()) * 210.0f + 330.0f, sy, false);
        safeSetFx(doc, out, "gain", 0.85f);
        connectAudioPair(doc, registry, tap, out);
        plan.scopeTapId = tap;
        plan.masterOutId = out;
        plan.panelKnobs.push_back({out, "core.audio_out", "gain", "Output", "Master", 0.85f});
        dst = tap;
    }

    uint64_t prevId = drySrc;
    for (const auto& st : chosen) {
        const uint64_t stId = doc.addNode(registry, st.typeId, cx, sy, false);
        const float p1v = st.p1Min + uf(rng) * (st.p1Max - st.p1Min);
        safeSetFx(doc, stId, st.p1, p1v);
        safeSetFx(doc, stId, st.p2, st.p2Val);
        if (st.typeId == "fx.tape_echo")
            safeSetFx(doc, stId, "feedback", 0.28f);
        else if (st.typeId == "fx.tape_damage")
            safeSetFx(doc, stId, "hiss", 0.06f);
        connectAudioIntoFxStage(doc, registry, prevId, stId, st.typeId);

        const std::string secName = "FX: " + st.label;
        plan.fxStageNodes.emplace_back(secName, stId);
        plan.panelKnobs.push_back({stId, st.typeId, st.p1, st.label, secName, p1v});
        // Add secondary parameter for rich per-FX sections!
        if (const auto* meta = registry.find(st.typeId); meta && meta->parameters.size() >= 2) {
            for (const auto& pd : meta->parameters) {
                const std::string_view pid(pd.id);
                if (pid != st.p1 && (pid == st.p2 || pid == "mix" || pid == "feedback" || pid == "ratio" || pid == "depth")) {
                    plan.panelKnobs.push_back({stId, st.typeId, pd.id, pd.displayName, secName,
                        (pid == st.p2) ? st.p2Val : pd.defaultValue});
                    break;
                }
            }
        }
        prevId = stId;
        cx += 210.0f;
    }

    // 4. True Stereo Dry/Wet Crossfade Macro (one Dry/Wet knob drives BOTH L & R equally via ui.widget_knob!)
    if (recipe.mode == LabMode::FxChain && drySrc != 0 && prevId != 0 && dst != 0
        && registry.find("util.xfade") != nullptr) {
        const uint64_t xfadeL = doc.addNode(registry, "util.xfade", cx, sy - 45.0f, false);
        const uint64_t xfadeR = doc.addNode(registry, "util.xfade", cx, sy + 100.0f, false);
        const float defaultWet = 0.72f;
        safeSetFx(doc, xfadeL, "mix", 0.0f);
        safeSetFx(doc, xfadeR, "mix", 0.0f);
        safeSetFx(doc, xfadeL, "eqPower", 0.0f);
        safeSetFx(doc, xfadeR, "eqPower", 0.0f);

        const auto* dryNode = doc.findNode(drySrc);
        const auto* wetNode = doc.findNode(prevId);
        if (dryNode && wetNode && doc.findNode(dst)) {
            const uint32_t dryAudCount = countPortsBySignal(registry, dryNode->typeId, core::SignalType::Audio, true);
            const uint32_t dryRightNth = (dryAudCount >= 2) ? 1u : 0u;
            connectNodes(doc, registry, drySrc, "", core::SignalType::Audio, xfadeL, "inA", 0, 0);
            connectNodes(doc, registry, drySrc, "", core::SignalType::Audio, xfadeR, "inA", dryRightNth, 0);

            const uint32_t wetAudCount = countPortsBySignal(registry, wetNode->typeId, core::SignalType::Audio, true);
            const uint32_t wetRightNth = (wetAudCount >= 2) ? 1u : 0u;
            connectNodes(doc, registry, prevId, "", core::SignalType::Audio, xfadeL, "inB", 0, 0);
            connectNodes(doc, registry, prevId, "", core::SignalType::Audio, xfadeR, "inB", wetRightNth, 0);
        }

        if (registry.find("ui.widget_knob") != nullptr) {
            const uint64_t dwCtrl = doc.addNode(registry, "ui.widget_knob", cx - 10.0f, sy - 160.0f, false);
            if (auto* dn = doc.findNode(dwCtrl)) dn->label = "Dry/Wet Macro";
            safeSetFx(doc, dwCtrl, "minVal", 0.0f);
            safeSetFx(doc, dwCtrl, "maxVal", 2.0f); // xfade mixCv scales * 0.5 -> exact 0..1 stereo wet!
            safeSetFx(doc, dwCtrl, "defaultVal", defaultWet * 2.0f);
            safeSetFx(doc, dwCtrl, "value", defaultWet);
            connectNodes(doc, registry, dwCtrl, "out", core::SignalType::CV, xfadeL, "mixCv");
            connectNodes(doc, registry, dwCtrl, "out", core::SignalType::CV, xfadeR, "mixCv");
            plan.dryWetNodeId = dwCtrl;
            plan.panelKnobs.push_back({dwCtrl, "ui.widget_knob", "value", "Dry/Wet", "Master", defaultWet});
        } else {
            safeSetFx(doc, xfadeL, "mix", defaultWet);
            safeSetFx(doc, xfadeR, "mix", defaultWet);
            plan.dryWetNodeId = xfadeL;
            plan.panelKnobs.push_back({xfadeL, "util.xfade", "mix", "Dry/Wet", "Master", defaultWet});
        }

        if (const auto* dstNodeNow = doc.findNode(dst)) {
            const uint32_t dstAudIn = countPortsBySignal(registry, dstNodeNow->typeId, core::SignalType::Audio, false);
            connectNodes(doc, registry, xfadeL, "out", core::SignalType::Audio, dst, "", 0, 0);
            if (dstAudIn >= 2)
                connectNodes(doc, registry, xfadeR, "out", core::SignalType::Audio, dst, "", 0, 1);
        }
        return;
    }

    if (dst != 0 && prevId != 0) {
        if (const auto* dstNode = doc.findNode(dst)) {
            const uint32_t dstAudIn = countPortsBySignal(registry, dstNode->typeId, core::SignalType::Audio, false);
            connectFxStageToAudioSink(doc, registry, prevId, dst, 0, (dstAudIn >= 2) ? 1u : 0u);
        }
    }
}

} // namespace plugit::model::detail
