#include "LabInternal.h"
#include "PatchBuilderHelper.h"
#include <algorithm>
#include <cmath>

namespace plugit::model::detail {

namespace {

void setParamRespectLock(PatchDocument& doc, uint64_t nodeId, const std::string& p, float v)
{
    if (const auto* n = doc.findNode(nodeId)) {
        if (n->isParamLocked(p))
            return;
    }
    doc.setNodeParam(nodeId, p, v, false);
}

bool isOscMonoOut(std::string_view oscType) noexcept
{
    return oscType == "osc.basic" || oscType == "osc.wavetable" || oscType == "osc.fm2" || oscType == "inst.karplus_pro";
}

uint64_t addPrimaryOsc(
    PatchDocument& doc, const LabRecipe& recipe, const LabPlannedVoiceAndFx& plan,
    std::mt19937& rng, const nodes::NodeRegistry& reg, LabPlannedVoiceAndFx& planOut,
    float vx, float vy, std::string& outOscType, uint64_t pitchSrcId, std::string_view pitchSrcPort, uint64_t gateSrcId, std::string_view gateSrcPort)
{
    std::uniform_real_distribution<float> uf(0.0f, 1.0f);
    switch (plan.source) {
    case LabSourceType::Supersaw:  outOscType = "osc.supersaw"; break;
    case LabSourceType::Wavetable: outOscType = "osc.wavetable"; break;
    case LabSourceType::Fm:        outOscType = "osc.fm2"; break;
    case LabSourceType::Additive:  outOscType = "inst.additive"; break;
    case LabSourceType::Pluck:     outOscType = "inst.karplus_pro"; break;
    case LabSourceType::WestCoast: outOscType = "osc.fm2"; break;
    case LabSourceType::Formant:   outOscType = "osc.wavetable"; break;
    case LabSourceType::Subtractive:
    case LabSourceType::Auto:
    default:                       outOscType = "osc.basic"; break;
    }
    if (plan.architecture == LabVoiceArchitecture::Weird && recipe.source == LabSourceType::Auto)
        outOscType = "osc.fm2";
    if (reg.find(outOscType) == nullptr)
        outOscType = "osc.basic";

    const uint64_t oscId = doc.addNode(reg, outOscType, vx + 310.0f, vy + 40.0f, false);
    connectNodes(doc, reg, pitchSrcId, pitchSrcPort, core::SignalType::CV, oscId, "pitchCv");

    if (outOscType == "osc.supersaw") {
        const float det = (plan.architecture == LabVoiceArchitecture::Pad) ? 0.48f : (0.24f + uf(rng) * 0.25f);
        setParamRespectLock(doc, oscId, "detune", det);
        setParamRespectLock(doc, oscId, "spread", 0.72f);
        setParamRespectLock(doc, oscId, "level", 0.75f);
        planOut.panelKnobs.push_back({oscId, outOscType, "detune", "Detune", "Oscillator", det});
        planOut.panelKnobs.push_back({oscId, outOscType, "spread", "Spread", "Oscillator", 0.72f});
    } else if (outOscType == "osc.wavetable") {
        const float m = 0.2f + uf(rng) * 0.6f;
        setParamRespectLock(doc, oscId, "morph", m);
        setParamRespectLock(doc, oscId, "level", 0.80f);
        planOut.panelKnobs.push_back({oscId, outOscType, "morph", "Wave", "Oscillator", m});
    } else if (outOscType == "osc.fm2") {
        const float ratio = (plan.architecture == LabVoiceArchitecture::Pluck || plan.chosenFlavour == "Bell") ? 3.5f
            : ((plan.architecture == LabVoiceArchitecture::Bass) ? 1.0f : 2.0f);
        const float idx = (plan.architecture == LabVoiceArchitecture::Weird) ? 3.4f
            : (plan.source == LabSourceType::WestCoast ? 2.8f : (1.1f + uf(rng) * 2.2f));
        setParamRespectLock(doc, oscId, "ratio", ratio);
        setParamRespectLock(doc, oscId, "index", idx);
        setParamRespectLock(doc, oscId, "feedback", 0.16f);
        setParamRespectLock(doc, oscId, "level", 0.80f);
        planOut.panelKnobs.push_back({oscId, outOscType, "ratio", "FM Ratio", "Oscillator", ratio});
        planOut.panelKnobs.push_back({oscId, outOscType, "index", "FM Index", "Oscillator", idx});
    } else if (outOscType == "inst.additive") {
        connectNodes(doc, reg, gateSrcId, gateSrcPort, core::SignalType::CV, oscId, "gateCv");
        const float parts = (plan.architecture == LabVoiceArchitecture::Pad) ? 64.0f : 32.0f;
        const float tilt = (plan.architecture == LabVoiceArchitecture::Keys) ? -0.15f : 0.10f;
        setParamRespectLock(doc, oscId, "partials", parts);
        setParamRespectLock(doc, oscId, "oddEven", tilt);
        setParamRespectLock(doc, oscId, "level", 0.65f);
        planOut.panelKnobs.push_back({oscId, outOscType, "partials", "Partials", "Oscillator", parts});
        planOut.panelKnobs.push_back({oscId, outOscType, "oddEven", "Tilt", "Oscillator", tilt});
    } else if (outOscType == "inst.karplus_pro") {
        connectNodes(doc, reg, gateSrcId, gateSrcPort, core::SignalType::CV, oscId, "trigCv");
        const float damp = 0.22f + uf(rng) * 0.25f;
        const float dec = 0.991f + 0.005f * std::clamp(static_cast<float>(recipe.instrumentComplexity) / 100.0f, 0.0f, 1.0f);
        setParamRespectLock(doc, oscId, "damp", damp);
        setParamRespectLock(doc, oscId, "decay", dec);
        planOut.panelKnobs.push_back({oscId, outOscType, "damp", "Damp", "Oscillator", damp});
        planOut.panelKnobs.push_back({oscId, outOscType, "decay", "Pluck Decay", "Oscillator", dec});
    } else {
        float wf = 2.0f; // Saw default
        if (plan.architecture == LabVoiceArchitecture::Bass)
            wf = (uf(rng) < 0.45f) ? 3.0f : 2.0f; // Square / Saw
        else if (plan.architecture == LabVoiceArchitecture::Lead)
            wf = 2.0f; // Saw
        else if (plan.architecture == LabVoiceArchitecture::Pad)
            wf = (uf(rng) < 0.50f) ? 1.0f : 3.0f; // Tri / Pulse
        else if (plan.architecture == LabVoiceArchitecture::Keys)
            wf = (uf(rng) < 0.55f) ? 0.0f : 1.0f; // Sine / Tri
        else if (plan.architecture == LabVoiceArchitecture::Pluck)
            wf = 3.0f; // Pulse / Square
        else if (plan.architecture == LabVoiceArchitecture::Weird)
            wf = (uf(rng) < 0.50f) ? 3.0f : 2.0f; // Square / Saw
        const float pw = 0.30f + uf(rng) * 0.35f;
        setParamRespectLock(doc, oscId, "waveform", wf);
        setParamRespectLock(doc, oscId, "pulseWidth", pw);
        setParamRespectLock(doc, oscId, "fmAmount", 0.0f);
        setParamRespectLock(doc, oscId, "level", 0.80f);
        planOut.panelKnobs.push_back({oscId, outOscType, "waveform", "Waveform", "Oscillator", wf});
        planOut.panelKnobs.push_back({oscId, outOscType, "pulseWidth", "Width", "Oscillator", pw});
    }
    return oscId;
}

struct BlendedFlavourTraits {
    float cutoffMult = 1.0f;
    float resAdd = 0.0f;
    float driveMult = 1.0f;
    float attackMult = 1.0f;
    float releaseMult = 1.0f;
    float detuneMult = 1.0f;
    bool wantSub = false;
    bool wantFold = false;
};

BlendedFlavourTraits blendFlavourTraits(const LabRecipe& recipe) noexcept
{
    BlendedFlavourTraits t;
    if (!recipe.blendFlavourTags || recipe.instrumentFlavourTags.empty())
        return t;
    for (const auto& tag : recipe.instrumentFlavourTags) {
        if (tag == "Warm" || tag == "Velvet" || tag == "Organic") {
            t.cutoffMult *= 0.80f; t.driveMult *= 1.15f; t.attackMult *= 1.25f; t.releaseMult *= 1.20f;
        } else if (tag == "Bright" || tag == "Airy" || tag == "Glassy") {
            t.cutoffMult *= 1.38f; t.resAdd += 0.06f; t.detuneMult *= 1.15f;
        } else if (tag == "Dirty" || tag == "Gritty" || tag == "Razor") {
            t.driveMult *= 1.48f; t.resAdd += 0.12f; t.wantFold = true;
        } else if (tag == "Sub" || tag == "Bass") {
            t.cutoffMult *= 0.72f; t.wantSub = true;
        } else if (tag == "Lush" || tag == "Dreamy" || tag == "Pad") {
            t.attackMult *= 1.55f; t.releaseMult *= 1.65f; t.detuneMult *= 1.35f;
        } else if (tag == "Punchy" || tag == "Pluck" || tag == "Woody") {
            t.attackMult *= 0.45f; t.releaseMult *= 0.62f;
        } else if (tag == "Metallic" || tag == "Electric") {
            t.resAdd += 0.10f; t.driveMult *= 1.25f;
        }
    }
    t.cutoffMult = std::clamp(t.cutoffMult, 0.38f, 2.8f);
    t.resAdd = std::clamp(t.resAdd, -0.15f, 0.32f);
    t.driveMult = std::clamp(t.driveMult, 0.65f, 2.6f);
    t.attackMult = std::clamp(t.attackMult, 0.25f, 2.0f);
    t.releaseMult = std::clamp(t.releaseMult, 0.30f, 1.30f);
    t.detuneMult = std::clamp(t.detuneMult, 0.55f, 1.9f);
    return t;
}

} // namespace

void buildVoiceArchitectureChain(
    PatchDocument& targetDoc,
    PatchDocument& voiceDoc,
    uint64_t voiceInfoId,
    uint64_t voiceOutId,
    const LabRecipe& recipe,
    LabPlannedVoiceAndFx& plan,
    LabSectionRngs& rngs,
    const nodes::NodeRegistry& registry,
    bool,
    float,
    float)
{
    std::uniform_real_distribution<float> uf(0.0f, 1.0f);
    const BlendedFlavourTraits blend = blendFlavourTraits(recipe);
    const float cNorm = std::clamp(static_cast<float>(recipe.instrumentComplexity) / 100.0f, 0.0f, 1.0f);
    const float crNorm = std::clamp(static_cast<float>(recipe.creativity) / 100.0f, 0.0f, 1.0f);
    const float vx = 40.0f;
    const float vy = 60.0f;

    // 1. Pitch pipeline: optional Slew Glide + organic per-voice Drift (using real math.attenuverter!)
    uint64_t pitchBusNodeId = voiceInfoId;
    std::string pitchBusPort = "pitchCv";
    if (plan.glide) {
        const uint64_t slewId = voiceDoc.addNode(registry, "mod.slew", vx + 115.0f, vy + 20.0f, false);
        const float glideMs = (plan.architecture == LabVoiceArchitecture::Lead) ? 65.0f : 42.0f;
        setParamRespectLock(voiceDoc, slewId, "riseMs", glideMs);
        setParamRespectLock(voiceDoc, slewId, "fallMs", glideMs);
        connectNodes(voiceDoc, registry, voiceInfoId, "pitchCv", core::SignalType::CV, slewId, "in");
        pitchBusNodeId = slewId;
        pitchBusPort = "out";
        plan.panelKnobs.push_back({slewId, "mod.slew", "riseMs", "Glide", "Oscillator", glideMs});
    }

    if (recipe.perNoteDrift && registry.find("math.attenuverter") != nullptr && registry.find("math.arith") != nullptr) {
        const uint64_t driftScale = voiceDoc.addNode(registry, "math.attenuverter", vx + 170.0f, vy + 95.0f, false);
        const float driftAmt = ((plan.architecture == LabVoiceArchitecture::Pad || plan.architecture == LabVoiceArchitecture::Weird)
            ? 0.025f : 0.012f) * blend.detuneMult;
        setParamRespectLock(voiceDoc, driftScale, "amount", std::clamp(driftAmt, 0.002f, 0.06f));
        connectNodes(voiceDoc, registry, voiceInfoId, "randomCv", core::SignalType::CV, driftScale, "in");

        const uint64_t pitchMix = voiceDoc.addNode(registry, "math.arith", vx + 235.0f, vy + 35.0f, false);
        setParamRespectLock(voiceDoc, pitchMix, "op", 0.0f); // Add
        connectNodes(voiceDoc, registry, pitchBusNodeId, pitchBusPort, core::SignalType::CV, pitchMix, "a");
        connectNodes(voiceDoc, registry, driftScale, "out", core::SignalType::CV, pitchMix, "b");
        pitchBusNodeId = pitchMix;
        pitchBusPort = "out";
    }

    // 2. Primary Oscillator + Explicit/Auto Architecture Layering
    std::string oscType;
    const uint64_t oscId = addPrimaryOsc(
        voiceDoc, recipe, plan, rngs.osc, registry, plan, vx, vy, oscType,
        pitchBusNodeId, pitchBusPort, voiceInfoId, "gateCv");

    uint64_t preFilterAudioId = oscId;
    const uint32_t preFilterPortIdx = 0;

    bool addSubLayer = false;
    bool addDualOsc = false;
    bool addFmLayer = false;
    switch (recipe.layerMode) {
    case LabLayerMode::Single:
        break;
    case LabLayerMode::SubLayer:
        addSubLayer = true;
        break;
    case LabLayerMode::DualDetuned:
        addDualOsc = true;
        break;
    case LabLayerMode::HybridFmSub:
        addSubLayer = true;
        addFmLayer = true;
        break;
    case LabLayerMode::Auto:
    default:
        addSubLayer = (plan.architecture == LabVoiceArchitecture::Bass)
            || blend.wantSub
            || (plan.architecture == LabVoiceArchitecture::Pad && cNorm >= 0.40f)
            || (plan.architecture == LabVoiceArchitecture::Keys && cNorm >= 0.65f);
        addDualOsc = addSubLayer && (plan.architecture == LabVoiceArchitecture::Lead);
        break;
    }

    if ((addSubLayer || addDualOsc || addFmLayer) && registry.find("util.mixer4") != nullptr) {
        const uint64_t mixId = voiceDoc.addNode(registry, "util.mixer4", vx + 495.0f, vy + 70.0f, false);
        connectNodes(voiceDoc, registry, oscId, "", core::SignalType::Audio, mixId, "in1", preFilterPortIdx, 0);
        int nextIn = 2;

        if (addSubLayer && registry.find("osc.sub") != nullptr) {
            const uint64_t subId = voiceDoc.addNode(registry, "osc.sub", vx + 310.0f, vy + 185.0f, false);
            const float subLvl = (plan.architecture == LabVoiceArchitecture::Bass || blend.wantSub) ? 0.62f : 0.34f;
            setParamRespectLock(voiceDoc, subId, "level", subLvl);
            setParamRespectLock(voiceDoc, subId, "squareMix", (plan.architecture == LabVoiceArchitecture::Bass) ? 0.65f : 0.25f);
            connectNodes(voiceDoc, registry, pitchBusNodeId, pitchBusPort, core::SignalType::CV, subId, "pitchCv");
            connectNodes(voiceDoc, registry, subId, "out", core::SignalType::Audio, mixId, "in" + std::to_string(nextIn++));
            if (plan.architecture == LabVoiceArchitecture::Bass || recipe.layerMode == LabLayerMode::SubLayer || recipe.layerMode == LabLayerMode::HybridFmSub)
                plan.panelKnobs.push_back({subId, "osc.sub", "level", "Sub Level", "Oscillator", subLvl});
        }

        if (addDualOsc && registry.find("osc.basic") != nullptr && nextIn <= 4) {
            uint64_t osc2Pitch = pitchBusNodeId;
            std::string osc2PitchPort = pitchBusPort;
            if (registry.find("math.attenuverter") != nullptr && registry.find("math.arith") != nullptr) {
                const uint64_t detOff = voiceDoc.addNode(registry, "math.attenuverter", vx + 225.0f, vy + 275.0f, false);
                const float detAmt = (0.008f + uf(rngs.osc) * 0.012f) * blend.detuneMult;
                setParamRespectLock(voiceDoc, detOff, "amount", std::clamp(detAmt, 0.003f, 0.04f));
                connectNodes(voiceDoc, registry, voiceInfoId, "gateCv", core::SignalType::CV, detOff, "in");
                const uint64_t detAdd = voiceDoc.addNode(registry, "math.arith", vx + 265.0f, vy + 285.0f, false);
                setParamRespectLock(voiceDoc, detAdd, "op", 0.0f);
                connectNodes(voiceDoc, registry, pitchBusNodeId, pitchBusPort, core::SignalType::CV, detAdd, "a");
                connectNodes(voiceDoc, registry, detOff, "out", core::SignalType::CV, detAdd, "b");
                osc2Pitch = detAdd;
                osc2PitchPort = "out";
            }
            const uint64_t osc2 = voiceDoc.addNode(registry, "osc.basic", vx + 310.0f, vy + 285.0f, false);
            setParamRespectLock(voiceDoc, osc2, "waveform", (plan.architecture == LabVoiceArchitecture::Pad) ? 1.0f : 2.0f);
            setParamRespectLock(voiceDoc, osc2, "level", 0.55f);
            connectNodes(voiceDoc, registry, osc2Pitch, osc2PitchPort, core::SignalType::CV, osc2, "pitchCv");
            connectNodes(voiceDoc, registry, osc2, "out", core::SignalType::Audio, mixId, "in" + std::to_string(nextIn++));
            plan.panelKnobs.push_back({osc2, "osc.basic", "level", "Layer 2", "Oscillator", 0.55f});
        }

        if (addFmLayer && registry.find("osc.fm2") != nullptr && nextIn <= 4) {
            const uint64_t fm2 = voiceDoc.addNode(registry, "osc.fm2", vx + 310.0f, vy + 285.0f, false);
            setParamRespectLock(voiceDoc, fm2, "ratio", 2.0f);
            setParamRespectLock(voiceDoc, fm2, "index", 1.6f + uf(rngs.osc) * 1.4f);
            setParamRespectLock(voiceDoc, fm2, "level", 0.45f);
            connectNodes(voiceDoc, registry, pitchBusNodeId, pitchBusPort, core::SignalType::CV, fm2, "pitchCv");
            connectNodes(voiceDoc, registry, fm2, "out", core::SignalType::Audio, mixId, "in" + std::to_string(nextIn++));
            plan.panelKnobs.push_back({fm2, "osc.fm2", "index", "FM Layer", "Oscillator", 1.8f});
        }

        preFilterAudioId = mixId;
    }

    // Lead / WestCoast / Dirty wavefolding pre-filter texture
    if ((plan.architecture == LabVoiceArchitecture::Lead || plan.source == LabSourceType::WestCoast
         || plan.architecture == LabVoiceArchitecture::Weird || blend.wantFold)
        && registry.find("fx.wavefolder_pro") != nullptr) {
        const uint64_t wfId = voiceDoc.addNode(registry, "fx.wavefolder_pro", vx + 545.0f, vy + 140.0f, false);
        const float folds = std::clamp(((plan.architecture == LabVoiceArchitecture::Weird) ? 3.8f : 2.3f) * blend.driveMult * 0.85f, 1.0f, 6.0f);
        setParamRespectLock(voiceDoc, wfId, "folds", folds);
        setParamRespectLock(voiceDoc, wfId, "mix", 0.72f);
        connectNodes(voiceDoc, registry, preFilterAudioId, "", core::SignalType::Audio, wfId, "inL");
        connectNodes(voiceDoc, registry, preFilterAudioId, "", core::SignalType::Audio, wfId, "inR");
        preFilterAudioId = wfId;
        plan.panelKnobs.push_back({wfId, "fx.wavefolder_pro", "folds",
            (plan.architecture == LabVoiceArchitecture::Lead ? "Sync / Fold" : "Warp"), "Oscillator", folds});
    }

    // 3. Filter selection (explicit LabFilterFamily overrides architecture default)
    std::string fltType = "flt.svf";
    std::string fltCutoffParam = "cutoffHz";
    std::string fltResParam = "resonance";
    std::string fltCvPort = "cutoffCv";
    switch (recipe.filterFamily) {
    case LabFilterFamily::Svf:         fltType = "flt.svf"; break;
    case LabFilterFamily::MoogLadder:  fltType = "flt.moog_ladder_nl"; break;
    case LabFilterFamily::DiodeLadder: fltType = "flt.diode_ladder"; break;
    case LabFilterFamily::Korg35:      fltType = "flt.korg35_ms20"; break;
    case LabFilterFamily::OberheimSem: fltType = "flt.oberheim_sem"; break;
    case LabFilterFamily::LpgVactrol:
        fltType = "flt.lpg_vactrol"; fltCutoffParam = "cutoffOrPitch"; fltResParam = "resOrRing"; fltCvPort = "cvMod";
        break;
    case LabFilterFamily::Formant:
        fltType = "flt.formant_vowel"; fltCutoffParam = "vowel"; fltResParam = "q"; fltCvPort = "vowelCv";
        break;
    case LabFilterFamily::Comb:
        fltType = "flt.comb"; fltCutoffParam = "delayMs"; fltResParam = "feedback"; fltCvPort = "delayMsCv";
        break;
    case LabFilterFamily::Auto:
    default:
        if (plan.source == LabSourceType::WestCoast || plan.architecture == LabVoiceArchitecture::Pluck) {
            fltType = "flt.lpg_vactrol"; fltCutoffParam = "cutoffOrPitch"; fltResParam = "resOrRing"; fltCvPort = "cvMod";
        } else if (plan.source == LabSourceType::Formant) {
            fltType = "flt.formant_vowel"; fltCutoffParam = "vowel"; fltResParam = "q"; fltCvPort = "vowelCv";
        } else if (plan.architecture == LabVoiceArchitecture::Bass) {
            fltType = "flt.diode_ladder";
        } else if (plan.architecture == LabVoiceArchitecture::Keys || plan.architecture == LabVoiceArchitecture::Lead) {
            fltType = "flt.moog_ladder_nl";
        }
        break;
    }
    if (registry.find(fltType) == nullptr) {
        fltType = "flt.svf"; fltCutoffParam = "cutoffHz"; fltResParam = "resonance"; fltCvPort = "cutoffCv";
    }

    const uint64_t fltId = voiceDoc.addNode(registry, fltType, vx + 660.0f, vy + 70.0f, false);
    float cutoffDef = 2200.0f;
    float resDef = 0.25f + crNorm * 0.28f;
    if (plan.architecture == LabVoiceArchitecture::Bass)      { cutoffDef = 680.0f + cNorm * 650.0f; resDef = 0.54f; }
    else if (plan.architecture == LabVoiceArchitecture::Pad)  { cutoffDef = 1350.0f + uf(rngs.filter) * 900.0f; resDef = 0.34f; }
    else if (plan.architecture == LabVoiceArchitecture::Lead) { cutoffDef = 2800.0f + uf(rngs.filter) * 1800.0f; resDef = 0.42f; }
    else if (plan.architecture == LabVoiceArchitecture::Pluck){ cutoffDef = 2400.0f; resDef = 0.45f; }
    else if (plan.architecture == LabVoiceArchitecture::Keys) { cutoffDef = 2100.0f + uf(rngs.filter) * 1200.0f; resDef = 0.28f; }
    cutoffDef = std::clamp(cutoffDef * blend.cutoffMult, 180.0f, 14000.0f);
    resDef = std::clamp(resDef + blend.resAdd, 0.05f, 0.88f);

    if (fltType == "flt.formant_vowel") {
        const float v = std::clamp(0.4f + uf(rngs.filter) * 2.8f, 0.0f, 4.0f);
        setParamRespectLock(voiceDoc, fltId, "vowel", v);
        setParamRespectLock(voiceDoc, fltId, "q", 11.0f);
        plan.panelKnobs.push_back({fltId, fltType, "vowel", "Vowel", "Filter", v});
        plan.panelKnobs.push_back({fltId, fltType, "q", "Formant Q", "Filter", 11.0f});
    } else if (fltType == "flt.comb") {
        const float dMs = 2.0f + uf(rngs.filter) * 10.0f;
        const float fb = std::clamp(0.42f + resDef * 0.32f, -0.82f, 0.82f);
        setParamRespectLock(voiceDoc, fltId, "delayMs", dMs);
        setParamRespectLock(voiceDoc, fltId, "feedback", fb);
        setParamRespectLock(voiceDoc, fltId, "damp", 0.30f);
        plan.panelKnobs.push_back({fltId, fltType, "delayMs", "Comb Pitch", "Filter", dMs});
        plan.panelKnobs.push_back({fltId, fltType, "feedback", "Comb Res", "Filter", fb});
    } else {
        setParamRespectLock(voiceDoc, fltId, fltCutoffParam, cutoffDef);
        setParamRespectLock(voiceDoc, fltId, fltResParam, resDef);
        if (fltType == "flt.diode_ladder" || fltType == "flt.moog_ladder_nl"
            || fltType == "flt.korg35_ms20" || fltType == "flt.oberheim_sem") {
            const float drv = std::clamp(((plan.architecture == LabVoiceArchitecture::Bass) ? 2.4f : 1.35f) * blend.driveMult, 0.6f, 6.0f);
            setParamRespectLock(voiceDoc, fltId, "drive", drv);
            plan.panelKnobs.push_back({fltId, fltType, "drive",
                (plan.architecture == LabVoiceArchitecture::Bass ? "Growl" : "Drive"), "Filter", drv});
        }
        plan.panelKnobs.push_back({fltId, fltType, fltCutoffParam,
            (plan.architecture == LabVoiceArchitecture::Keys ? "Brightness" : "Cutoff"), "Filter", cutoffDef});
        plan.panelKnobs.push_back({fltId, fltType, fltResParam,
            (plan.architecture == LabVoiceArchitecture::Lead ? "Bite" : "Resonance"), "Filter", resDef});
    }
    connectNodes(voiceDoc, registry, preFilterAudioId, "", core::SignalType::Audio, fltId, "in");

    // 4. Modulation Matrix into Filter Cutoff using REAL parameterized math.attenuverter
    uint64_t modSumNode = 0;
    auto pushCutoffMod = [&](uint64_t srcNodeId, const std::string& srcPort, const std::string& paramLabel, float amt, float px, float py) {
        if (registry.find("math.attenuverter") == nullptr) return;
        const uint64_t scaleId = voiceDoc.addNode(registry, "math.attenuverter", px, py, false);
        setParamRespectLock(voiceDoc, scaleId, "amount", amt);
        connectNodes(voiceDoc, registry, srcNodeId, srcPort, core::SignalType::CV, scaleId, "in");
        if (modSumNode == 0) {
            modSumNode = scaleId;
        } else if (registry.find("math.arith") != nullptr) {
            const uint64_t addId = voiceDoc.addNode(registry, "math.arith", px + 115.0f, py, false);
            setParamRespectLock(voiceDoc, addId, "op", 0.0f);
            connectNodes(voiceDoc, registry, modSumNode, "out", core::SignalType::CV, addId, "a");
            connectNodes(voiceDoc, registry, scaleId, "out", core::SignalType::CV, addId, "b");
            modSumNode = addId;
        }
        if (!paramLabel.empty())
            plan.panelKnobs.push_back({scaleId, "math.attenuverter", "amount", paramLabel, "Modulation", amt});
    };

    if (recipe.velocityMod) {
        const std::string lbl = (plan.architecture == LabVoiceArchitecture::Keys) ? "Velocity Sense" : "";
        pushCutoffMod(voiceInfoId, "velCv", lbl, 0.45f, vx + 310.0f, vy + 360.0f);
    }
    if (recipe.keyTrack) {
        const std::string lbl = (plan.architecture == LabVoiceArchitecture::Keys) ? "Key Follow" : "";
        pushCutoffMod(voiceInfoId, "pitchCv", lbl, 0.40f, vx + 310.0f, vy + 430.0f);
    }

    auto wireExplicitModSource = [&](LabModSource ms) {
        switch (ms) {
        case LabModSource::Lfo:
            if (registry.find("mod.lfo") != nullptr) {
                const uint64_t id = voiceDoc.addNode(registry, "mod.lfo", vx + 450.0f, vy + 350.0f, false);
                const float rate = 0.4f + uf(rngs.mod) * 4.2f;
                setParamRespectLock(voiceDoc, id, "rateHz", rate);
                setParamRespectLock(voiceDoc, id, "depth", 0.45f + crNorm * 0.3f);
                pushCutoffMod(id, "out", "", 0.38f, vx + 585.0f, vy + 350.0f);
                plan.panelKnobs.push_back({id, "mod.lfo", "rateHz", "LFO Rate", "Modulation", rate});
            }
            break;
        case LabModSource::Mseg:
            if (registry.find("mod.mseg_env") != nullptr) {
                const uint64_t id = voiceDoc.addNode(registry, "mod.mseg_env", vx + 450.0f, vy + 350.0f, false);
                const float rate = 0.25f + uf(rngs.mod) * 0.95f;
                setParamRespectLock(voiceDoc, id, "rateHz", rate);
                setParamRespectLock(voiceDoc, id, "loop", 1.0f);
                connectNodes(voiceDoc, registry, voiceInfoId, "gateCv", core::SignalType::CV, id, "gateCv");
                pushCutoffMod(id, "out", "MSEG Depth", 0.55f, vx + 585.0f, vy + 350.0f);
                plan.panelKnobs.push_back({id, "mod.mseg_env", "rateHz", "MSEG Rate", "Modulation", rate});
            }
            break;
        case LabModSource::StepLfo16:
            if (registry.find("mod.step_lfo16") != nullptr) {
                const uint64_t id = voiceDoc.addNode(registry, "mod.step_lfo16", vx + 450.0f, vy + 350.0f, false);
                const float rate = 2.0f + uf(rngs.mod) * 6.0f;
                setParamRespectLock(voiceDoc, id, "rateHz", rate);
                setParamRespectLock(voiceDoc, id, "glide", 0.25f);
                setParamRespectLock(voiceDoc, id, "steps", 16.0f);
                pushCutoffMod(id, "out", "Step Depth", 0.52f, vx + 585.0f, vy + 350.0f);
                plan.panelKnobs.push_back({id, "mod.step_lfo16", "rateHz", "Step Rate", "Modulation", rate});
            }
            break;
        case LabModSource::ChaosLorenz:
            if (registry.find("mod.chaos_lorenz") != nullptr) {
                const uint64_t id = voiceDoc.addNode(registry, "mod.chaos_lorenz", vx + 450.0f, vy + 350.0f, false);
                const float spd = 1.6f + uf(rngs.mod) * 5.2f;
                setParamRespectLock(voiceDoc, id, "speed", spd);
                pushCutoffMod(id, "xOut", "", 0.62f, vx + 585.0f, vy + 350.0f);
                plan.panelKnobs.push_back({id, "mod.chaos_lorenz", "speed", "Chaos Rate", "Modulation", spd});
            }
            break;
        case LabModSource::SampleHold:
            if (registry.find("mod.sample_hold_pro") != nullptr && registry.find("mod.lfo") != nullptr) {
                const uint64_t clk = voiceDoc.addNode(registry, "mod.lfo", vx + 310.0f, vy + 510.0f, false);
                setParamRespectLock(voiceDoc, clk, "rateHz", 2.0f + uf(rngs.mod) * 6.0f);
                const uint64_t sh = voiceDoc.addNode(registry, "mod.sample_hold_pro", vx + 450.0f, vy + 350.0f, false);
                setParamRespectLock(voiceDoc, sh, "paramA", 0.22f);
                setParamRespectLock(voiceDoc, sh, "paramB", 0.25f);
                connectNodes(voiceDoc, registry, voiceInfoId, "randomCv", core::SignalType::CV, sh, "in");
                connectNodes(voiceDoc, registry, clk, "out", core::SignalType::CV, sh, "trigOrB");
                pushCutoffMod(sh, "out", "S&H Depth", 0.50f, vx + 585.0f, vy + 350.0f);
            }
            break;
        case LabModSource::RandomWalk:
            if (registry.find("mod.random_walk") != nullptr) {
                const uint64_t id = voiceDoc.addNode(registry, "mod.random_walk", vx + 450.0f, vy + 350.0f, false);
                const float stp = 0.01f + uf(rngs.mod) * 0.03f;
                setParamRespectLock(voiceDoc, id, "stepSize", stp);
                pushCutoffMod(id, "out", "", 0.45f, vx + 585.0f, vy + 350.0f);
                plan.panelKnobs.push_back({id, "mod.random_walk", "stepSize", "Drift Step", "Modulation", stp});
            }
            break;
        case LabModSource::EnvelopeAr:
            if (registry.find("mod.ar") != nullptr) {
                const uint64_t id = voiceDoc.addNode(registry, "mod.ar", vx + 450.0f, vy + 350.0f, false);
                setParamRespectLock(voiceDoc, id, "attack", 0.002f + uf(rngs.mod) * 0.02f);
                setParamRespectLock(voiceDoc, id, "release", 0.12f + uf(rngs.mod) * 0.30f);
                connectNodes(voiceDoc, registry, voiceInfoId, "gateCv", core::SignalType::CV, id, "trigCv");
                pushCutoffMod(id, "envOut", "Filter Punch", 0.72f, vx + 585.0f, vy + 350.0f);
            }
            break;
        case LabModSource::Auto:
        default:
            break;
        }
    };

    if (recipe.modSource != LabModSource::Auto) {
        wireExplicitModSource(recipe.modSource);
    } else if (plan.architecture == LabVoiceArchitecture::Pad) {
        if (registry.find("mod.mseg_env") != nullptr) {
            const uint64_t msegId = voiceDoc.addNode(registry, "mod.mseg_env", vx + 450.0f, vy + 350.0f, false);
            setParamRespectLock(voiceDoc, msegId, "rateHz", 0.35f);
            setParamRespectLock(voiceDoc, msegId, "loop", 1.0f);
            connectNodes(voiceDoc, registry, voiceInfoId, "gateCv", core::SignalType::CV, msegId, "gateCv");
            pushCutoffMod(msegId, "out", "Swell Morph", 0.55f, vx + 585.0f, vy + 350.0f);
        }
        if (registry.find("mod.lfo") != nullptr) {
            const uint64_t lfo1 = voiceDoc.addNode(registry, "mod.lfo", vx + 450.0f, vy + 440.0f, false);
            const uint64_t lfo2 = voiceDoc.addNode(registry, "mod.lfo", vx + 450.0f, vy + 520.0f, false);
            setParamRespectLock(voiceDoc, lfo1, "rateHz", 0.35f + uf(rngs.mod) * 0.25f);
            setParamRespectLock(voiceDoc, lfo1, "depth", 0.48f);
            setParamRespectLock(voiceDoc, lfo2, "rateHz", 0.14f + uf(rngs.mod) * 0.18f);
            setParamRespectLock(voiceDoc, lfo2, "depth", 0.35f);
            pushCutoffMod(lfo1, "out", "Filter Sweep", 0.42f, vx + 585.0f, vy + 440.0f);
            if (oscType == "osc.wavetable" || oscType == "inst.additive")
                connectNodes(voiceDoc, registry, lfo2, "out", core::SignalType::CV, oscId, "morphCv");
        }
    } else if (plan.architecture == LabVoiceArchitecture::Weird && registry.find("mod.chaos_lorenz") != nullptr) {
        const uint64_t chaosId = voiceDoc.addNode(registry, "mod.chaos_lorenz", vx + 450.0f, vy + 350.0f, false);
        const float spd = 2.8f + crNorm * 4.0f;
        setParamRespectLock(voiceDoc, chaosId, "speed", spd);
        pushCutoffMod(chaosId, "xOut", "", 0.65f, vx + 585.0f, vy + 350.0f);
        plan.panelKnobs.push_back({chaosId, "mod.chaos_lorenz", "speed", "Chaos Rate", "Modulation", spd});
        if (registry.find("mod.random_walk") != nullptr) {
            const uint64_t rwId = voiceDoc.addNode(registry, "mod.random_walk", vx + 450.0f, vy + 440.0f, false);
            setParamRespectLock(voiceDoc, rwId, "stepSize", 0.014f);
            plan.panelKnobs.push_back({rwId, "mod.random_walk", "stepSize", "Entropy", "Modulation", 0.014f});
        }
    } else if (plan.architecture == LabVoiceArchitecture::Bass && registry.find("mod.ar") != nullptr) {
        const uint64_t punchId = voiceDoc.addNode(registry, "mod.ar", vx + 450.0f, vy + 350.0f, false);
        setParamRespectLock(voiceDoc, punchId, "attack", 0.002f);
        setParamRespectLock(voiceDoc, punchId, "release", 0.14f);
        connectNodes(voiceDoc, registry, voiceInfoId, "gateCv", core::SignalType::CV, punchId, "trigCv");
        pushCutoffMod(punchId, "envOut", "Filter Punch", 0.72f, vx + 585.0f, vy + 350.0f);
    } else if (registry.find("mod.lfo") != nullptr && cNorm >= 0.35f) {
        const uint64_t lfoId = voiceDoc.addNode(registry, "mod.lfo", vx + 450.0f, vy + 350.0f, false);
        const float rate = 0.4f + uf(rngs.mod) * 3.8f;
        setParamRespectLock(voiceDoc, lfoId, "rateHz", rate);
        setParamRespectLock(voiceDoc, lfoId, "depth", 0.40f + crNorm * 0.3f);
        pushCutoffMod(lfoId, "out", "", 0.32f, vx + 585.0f, vy + 350.0f);
        plan.panelKnobs.push_back({lfoId, "mod.lfo", "rateHz", "LFO Rate", "Modulation", rate});
    }

    if (modSumNode != 0)
        connectNodes(voiceDoc, registry, modSumNode, "out", core::SignalType::CV, fltId, fltCvPort);

    // 5. Amp Envelope (Pluck uses fast Trig Env; others use tuned ADSR) + VCA (util.gain w/ ZERO base bleed!)
    const uint64_t vcaId = voiceDoc.addNode(registry, "util.gain", vx + 870.0f, vy + 70.0f, false);
    setParamRespectLock(voiceDoc, vcaId, "gain", 0.0f);
    connectNodes(voiceDoc, registry, fltId, "out", core::SignalType::Audio, vcaId, "in");

    if (plan.architecture == LabVoiceArchitecture::Pluck && registry.find("mod.trig_env") != nullptr) {
        const uint64_t trigId = voiceDoc.addNode(registry, "mod.trig_env", vx + 660.0f, vy + 240.0f, false);
        const float decMs = std::clamp((280.0f + uf(rngs.env) * 180.0f) * blend.releaseMult, 60.0f, 1200.0f);
        setParamRespectLock(voiceDoc, trigId, "attackMs", 1.5f);
        setParamRespectLock(voiceDoc, trigId, "holdMs", 12.0f);
        setParamRespectLock(voiceDoc, trigId, "decayMs", decMs);
        connectNodes(voiceDoc, registry, voiceInfoId, "gateCv", core::SignalType::CV, trigId, "trigCv");
        connectNodes(voiceDoc, registry, trigId, "envOut", core::SignalType::CV, vcaId, "modCv");
        plan.ampAdsrId = trigId;
        plan.panelKnobs.push_back({trigId, "mod.trig_env", "decayMs", "Timbre Decay", "Amp Env", decMs});
    } else {
        const uint64_t adsrId = voiceDoc.addNode(registry, "mod.adsr", vx + 660.0f, vy + 240.0f, false);
        float att = 0.010f, dec = 0.30f, sus = 0.65f, rel = 0.35f;
        if (plan.architecture == LabVoiceArchitecture::Pad)       { att = 0.42f; dec = 0.85f; sus = 0.85f; rel = 1.45f; }
        else if (plan.architecture == LabVoiceArchitecture::Bass) { att = 0.003f; dec = 0.16f; sus = 0.38f; rel = 0.14f; }
        else if (plan.architecture == LabVoiceArchitecture::Lead) { att = 0.008f; dec = 0.25f; sus = 0.78f; rel = 0.22f; }
        else if (plan.architecture == LabVoiceArchitecture::Keys) { att = 0.006f; dec = 0.48f; sus = 0.55f; rel = 0.42f; }
        else if (plan.architecture == LabVoiceArchitecture::Pluck){ att = 0.002f; dec = 0.22f; sus = 0.02f; rel = 0.20f; }

        att = std::clamp(att * blend.attackMult * (0.88f + uf(rngs.env) * 0.24f), 0.001f, 2.0f);
        dec = std::clamp(dec * (0.88f + uf(rngs.env) * 0.24f), 0.04f, 2.5f);
        sus = std::clamp(sus * (0.92f + uf(rngs.env) * 0.16f), 0.02f, 1.0f);
        rel = std::clamp(rel * blend.releaseMult * (0.88f + uf(rngs.env) * 0.18f), 0.04f, 1.65f);

        setParamRespectLock(voiceDoc, adsrId, "attack", att);
        setParamRespectLock(voiceDoc, adsrId, "decay", dec);
        setParamRespectLock(voiceDoc, adsrId, "sustain", sus);
        setParamRespectLock(voiceDoc, adsrId, "release", rel);
        connectNodes(voiceDoc, registry, voiceInfoId, "gateCv", core::SignalType::CV, adsrId, "gateCv");
        connectNodes(voiceDoc, registry, adsrId, "envOut", core::SignalType::CV, vcaId, "modCv");
        plan.ampAdsrId = adsrId;
        plan.panelKnobs.push_back({adsrId, "mod.adsr", "attack",
            (plan.architecture == LabVoiceArchitecture::Pad ? "Swell" : "Attack"), "Amp Env", att});
        plan.panelKnobs.push_back({adsrId, "mod.adsr", "decay", "Decay", "Amp Env", dec});
        plan.panelKnobs.push_back({adsrId, "mod.adsr", "sustain", "Sustain", "Amp Env", sus});
        plan.panelKnobs.push_back({adsrId, "mod.adsr", "release", "Release", "Amp Env", rel});
    }

    connectAudioPair(voiceDoc, registry, vcaId, voiceOutId);
    (void)targetDoc;
}

} // namespace plugit::model::detail
