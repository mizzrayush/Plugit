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

} // namespace

void buildVoiceArchitectureChain(
    PatchDocument& targetDoc,
    PatchDocument& voiceDoc,
    uint64_t voiceInfoId,
    uint64_t voiceOutId,
    const LabRecipe& recipe,
    LabPlannedVoiceAndFx& plan,
    std::mt19937& rng,
    const nodes::NodeRegistry& registry,
    bool,
    float,
    float)
{
    std::uniform_real_distribution<float> uf(0.0f, 1.0f);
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
        const float driftAmt = (plan.architecture == LabVoiceArchitecture::Pad || plan.architecture == LabVoiceArchitecture::Weird)
            ? 0.025f : 0.012f;
        setParamRespectLock(voiceDoc, driftScale, "amount", driftAmt);
        connectNodes(voiceDoc, registry, voiceInfoId, "randomCv", core::SignalType::CV, driftScale, "in");

        const uint64_t pitchMix = voiceDoc.addNode(registry, "math.arith", vx + 235.0f, vy + 35.0f, false);
        setParamRespectLock(voiceDoc, pitchMix, "op", 0.0f); // Add
        connectNodes(voiceDoc, registry, pitchBusNodeId, pitchBusPort, core::SignalType::CV, pitchMix, "a");
        connectNodes(voiceDoc, registry, driftScale, "out", core::SignalType::CV, pitchMix, "b");
        pitchBusNodeId = pitchMix;
        pitchBusPort = "out";
    }

    // 2. Primary Oscillator + Architecture Layers
    std::string oscType;
    const uint64_t oscId = addPrimaryOsc(
        voiceDoc, recipe, plan, rng, registry, plan, vx, vy, oscType,
        pitchBusNodeId, pitchBusPort, voiceInfoId, "gateCv");

    uint64_t preFilterAudioId = oscId;
    uint32_t preFilterPortIdx = 0;
    for (const auto& p : registry.find(oscType)->ports) {
        if (p.isOutput && p.type == core::SignalType::Audio) { break; }
        ++preFilterPortIdx;
    }

    // Dual Osc / Sub Osc / Wavefolder layering per architecture & WestCoast
    const bool needSub = (plan.architecture == LabVoiceArchitecture::Bass)
        || (plan.architecture == LabVoiceArchitecture::Pad && cNorm >= 0.40f)
        || (plan.architecture == LabVoiceArchitecture::Keys && cNorm >= 0.65f);
    if (needSub && registry.find("osc.sub") != nullptr && registry.find("util.mixer4") != nullptr) {
        const uint64_t subId = voiceDoc.addNode(registry, "osc.sub", vx + 310.0f, vy + 185.0f, false);
        const uint64_t mixId = voiceDoc.addNode(registry, "util.mixer4", vx + 495.0f, vy + 70.0f, false);
        const float subLvl = (plan.architecture == LabVoiceArchitecture::Bass) ? 0.62f : 0.34f;
        setParamRespectLock(voiceDoc, subId, "level", subLvl);
        setParamRespectLock(voiceDoc, subId, "squareMix", (plan.architecture == LabVoiceArchitecture::Bass) ? 0.65f : 0.25f);
        connectNodes(voiceDoc, registry, pitchBusNodeId, pitchBusPort, core::SignalType::CV, subId, "pitchCv");
        connectNodes(voiceDoc, registry, oscId, "", core::SignalType::Audio, mixId, "in1", preFilterPortIdx, 0);
        connectNodes(voiceDoc, registry, subId, "out", core::SignalType::Audio, mixId, "in2");
        if (plan.architecture == LabVoiceArchitecture::Lead && registry.find("osc.basic") != nullptr) {
            const uint64_t osc2 = voiceDoc.addNode(registry, "osc.basic", vx + 310.0f, vy + 285.0f, false);
            setParamRespectLock(voiceDoc, osc2, "waveform", 2.0f);
            setParamRespectLock(voiceDoc, osc2, "level", 0.55f);
            connectNodes(voiceDoc, registry, pitchBusNodeId, pitchBusPort, core::SignalType::CV, osc2, "pitchCv");
            connectNodes(voiceDoc, registry, osc2, "out", core::SignalType::Audio, mixId, "in3");
        }
        preFilterAudioId = mixId;
        if (plan.architecture == LabVoiceArchitecture::Bass)
            plan.panelKnobs.push_back({subId, "osc.sub", "level", "Sub Level", "Oscillator", subLvl});
    }

    // Lead / WestCoast wavefolding pre-filter texture
    if ((plan.architecture == LabVoiceArchitecture::Lead || plan.source == LabSourceType::WestCoast || plan.architecture == LabVoiceArchitecture::Weird)
        && registry.find("fx.wavefolder_pro") != nullptr) {
        const uint64_t wfId = voiceDoc.addNode(registry, "fx.wavefolder_pro", vx + 545.0f, vy + 140.0f, false);
        const float folds = (plan.architecture == LabVoiceArchitecture::Weird) ? 3.8f : 2.3f;
        setParamRespectLock(voiceDoc, wfId, "folds", folds);
        setParamRespectLock(voiceDoc, wfId, "mix", 0.72f);
        connectNodes(voiceDoc, registry, preFilterAudioId, "", core::SignalType::Audio, wfId, "inL");
        connectNodes(voiceDoc, registry, preFilterAudioId, "", core::SignalType::Audio, wfId, "inR");
        preFilterAudioId = wfId;
        plan.panelKnobs.push_back({wfId, "fx.wavefolder_pro", "folds",
            (plan.architecture == LabVoiceArchitecture::Lead ? "Sync / Fold" : "Warp"), "Oscillator", folds});
    }

    // 3. Filter selection per architecture / source
    std::string fltType = "flt.svf";
    std::string fltCutoffParam = "cutoffHz";
    std::string fltResParam = "resonance";
    std::string fltCvPort = "cutoffCv";
    if (plan.source == LabSourceType::WestCoast || plan.architecture == LabVoiceArchitecture::Pluck) {
        fltType = "flt.lpg_vactrol";
        fltCutoffParam = "cutoffOrPitch";
        fltResParam = "resOrRing";
        fltCvPort = "cvMod";
    } else if (plan.source == LabSourceType::Formant) {
        fltType = "flt.formant_vowel";
        fltCutoffParam = "vowel";
        fltResParam = "q";
        fltCvPort = "vowelCv";
    } else if (plan.architecture == LabVoiceArchitecture::Bass) {
        fltType = "flt.diode_ladder";
    } else if (plan.architecture == LabVoiceArchitecture::Keys || plan.architecture == LabVoiceArchitecture::Lead) {
        fltType = "flt.moog_ladder_nl";
    }
    if (registry.find(fltType) == nullptr) {
        fltType = "flt.svf"; fltCutoffParam = "cutoffHz"; fltResParam = "resonance"; fltCvPort = "cutoffCv";
    }

    const uint64_t fltId = voiceDoc.addNode(registry, fltType, vx + 660.0f, vy + 70.0f, false);
    float cutoffDef = 2200.0f;
    float resDef = 0.25f + crNorm * 0.28f;
    if (plan.architecture == LabVoiceArchitecture::Bass)      { cutoffDef = 680.0f + cNorm * 650.0f; resDef = 0.54f; }
    else if (plan.architecture == LabVoiceArchitecture::Pad)  { cutoffDef = 1350.0f + uf(rng) * 900.0f; resDef = 0.34f; }
    else if (plan.architecture == LabVoiceArchitecture::Lead) { cutoffDef = 2800.0f + uf(rng) * 1800.0f; resDef = 0.42f; }
    else if (plan.architecture == LabVoiceArchitecture::Pluck){ cutoffDef = 2400.0f; resDef = 0.45f; }
    else if (plan.architecture == LabVoiceArchitecture::Keys) { cutoffDef = 2100.0f + uf(rng) * 1200.0f; resDef = 0.28f; }

    if (fltType == "flt.formant_vowel") {
        setParamRespectLock(voiceDoc, fltId, "vowel", 1.2f);
        setParamRespectLock(voiceDoc, fltId, "q", 11.0f);
        plan.panelKnobs.push_back({fltId, fltType, "vowel", "Vowel", "Filter", 1.2f});
        plan.panelKnobs.push_back({fltId, fltType, "q", "Formant Q", "Filter", 11.0f});
    } else {
        setParamRespectLock(voiceDoc, fltId, fltCutoffParam, cutoffDef);
        setParamRespectLock(voiceDoc, fltId, fltResParam, resDef);
        if (fltType == "flt.diode_ladder" || fltType == "flt.moog_ladder_nl") {
            const float drv = (plan.architecture == LabVoiceArchitecture::Bass) ? 2.4f : 1.35f;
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

    // 4. Modulation Matrix into Filter Cutoff using REAL parameterized math.attenuverter (NO dead math.mul!)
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

    // Architecture-specific Modulators: Pad -> MSEG + dual LFO morph; Weird -> Chaos Lorenz; Bass -> AR Punch
    if (plan.architecture == LabVoiceArchitecture::Pad) {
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
            setParamRespectLock(voiceDoc, lfo1, "rateHz", 0.42f);
            setParamRespectLock(voiceDoc, lfo1, "depth", 0.48f);
            setParamRespectLock(voiceDoc, lfo2, "rateHz", 0.19f);
            setParamRespectLock(voiceDoc, lfo2, "depth", 0.35f);
            pushCutoffMod(lfo1, "out", "Filter Sweep", 0.42f, vx + 585.0f, vy + 440.0f);
            if (oscType == "osc.wavetable" || oscType == "inst.additive")
                connectNodes(voiceDoc, registry, lfo2, "out", core::SignalType::CV, oscId, "morphCv");
        }
    } else if (plan.architecture == LabVoiceArchitecture::Weird && registry.find("mod.chaos_lorenz") != nullptr) {
        const uint64_t chaosId = voiceDoc.addNode(registry, "mod.chaos_lorenz", vx + 450.0f, vy + 350.0f, false);
        setParamRespectLock(voiceDoc, chaosId, "speed", 2.8f + crNorm * 4.0f);
        pushCutoffMod(chaosId, "xOut", "", 0.65f, vx + 585.0f, vy + 350.0f);
        plan.panelKnobs.push_back({chaosId, "mod.chaos_lorenz", "speed", "Chaos Rate", "Modulation", 2.8f + crNorm * 4.0f});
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
        const float rate = 0.4f + uf(rng) * 3.8f;
        setParamRespectLock(voiceDoc, lfoId, "rateHz", rate);
        setParamRespectLock(voiceDoc, lfoId, "depth", 0.40f + crNorm * 0.3f);
        pushCutoffMod(lfoId, "out", "", 0.32f, vx + 585.0f, vy + 350.0f);
        plan.panelKnobs.push_back({lfoId, "mod.lfo", "rateHz", "LFO Rate", "Modulation", rate});
    }

    if (modSumNode != 0)
        connectNodes(voiceDoc, registry, modSumNode, "out", core::SignalType::CV, fltId, fltCvPort);

    // 5. Amp Envelope (Pluck uses fast Trig Env; others use tuned ADSR) + VCA (util.gain w/ ZERO base bleed!)
    const uint64_t vcaId = voiceDoc.addNode(registry, "util.gain", vx + 870.0f, vy + 70.0f, false);
    setParamRespectLock(voiceDoc, vcaId, "gain", 0.0f); // Driven strictly by Envelope (zero VCA bleed!)
    connectNodes(voiceDoc, registry, fltId, "out", core::SignalType::Audio, vcaId, "in");

    if (plan.architecture == LabVoiceArchitecture::Pluck && registry.find("mod.trig_env") != nullptr) {
        const uint64_t trigId = voiceDoc.addNode(registry, "mod.trig_env", vx + 660.0f, vy + 240.0f, false);
        setParamRespectLock(voiceDoc, trigId, "attackMs", 1.5f);
        setParamRespectLock(voiceDoc, trigId, "holdMs", 12.0f);
        setParamRespectLock(voiceDoc, trigId, "decayMs", 320.0f);
        connectNodes(voiceDoc, registry, voiceInfoId, "gateCv", core::SignalType::CV, trigId, "trigCv");
        connectNodes(voiceDoc, registry, trigId, "envOut", core::SignalType::CV, vcaId, "modCv");
        plan.ampAdsrId = trigId;
        plan.panelKnobs.push_back({trigId, "mod.trig_env", "decayMs", "Timbre Decay", "Amp Env", 320.0f});
    } else {
        const uint64_t adsrId = voiceDoc.addNode(registry, "mod.adsr", vx + 660.0f, vy + 240.0f, false);
        float att = 0.010f, dec = 0.30f, sus = 0.65f, rel = 0.35f;
        if (plan.architecture == LabVoiceArchitecture::Pad)       { att = 0.42f; dec = 0.85f; sus = 0.85f; rel = 1.45f; }
        else if (plan.architecture == LabVoiceArchitecture::Bass) { att = 0.003f; dec = 0.16f; sus = 0.38f; rel = 0.14f; }
        else if (plan.architecture == LabVoiceArchitecture::Lead) { att = 0.008f; dec = 0.25f; sus = 0.78f; rel = 0.22f; }
        else if (plan.architecture == LabVoiceArchitecture::Keys) { att = 0.006f; dec = 0.48f; sus = 0.55f; rel = 0.42f; }
        else if (plan.architecture == LabVoiceArchitecture::Pluck){ att = 0.002f; dec = 0.22f; sus = 0.02f; rel = 0.20f; }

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
