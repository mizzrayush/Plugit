#include "LabInternal.h"
#include "PatchBuilderHelper.h"
#include "plugit/core/datit/DatitCompilerFrontend.h"
#include <algorithm>
#include <array>
#include <vector>

namespace plugit::model::detail {

namespace {

void safeSetSp(PatchDocument& doc, uint64_t nodeId, const std::string& p, float v)
{
    if (const auto* n = doc.findNode(nodeId)) {
        if (n->isParamLocked(p))
            return;
    }
    doc.setNodeParam(nodeId, p, v, false);
}

std::string pickPrimaryFlavour(const LabRecipe& recipe, std::mt19937& rng, const char* fallback)
{
    if (!recipe.instrumentFlavourTags.empty()) {
        std::uniform_int_distribution<size_t> d(0, recipe.instrumentFlavourTags.size() - 1);
        return recipe.instrumentFlavourTags[d(rng)];
    }
    return fallback;
}

uint64_t addRootOutputBridge(
    PatchDocument& targetDoc, const nodes::NodeRegistry& registry,
    LabPlannedVoiceAndFx& plan, uint64_t srcNodeId, bool isInsideSubgraph,
    float x, float y, float masterGain = 0.85f)
{
    if (isInsideSubgraph) {
        const uint64_t outL = targetDoc.addNode(registry, "sub.out_audio", x, y - 30.0f, false);
        const uint64_t outR = targetDoc.addNode(registry, "sub.out_audio", x, y + 50.0f, false);
        safeSetSp(targetDoc, outL, "portIndex", 0.0f);
        safeSetSp(targetDoc, outR, "portIndex", 1.0f);
        connectNodes(targetDoc, registry, srcNodeId, "", core::SignalType::Audio, outL, "in", 0, 0);
        const uint32_t sAud = countPortsBySignal(registry, targetDoc.findNode(srcNodeId)->typeId, core::SignalType::Audio, true);
        connectNodes(targetDoc, registry, srcNodeId, "", core::SignalType::Audio, outR, "in", (sAud >= 2) ? 1u : 0u, 0);
        plan.masterOutId = outL;
        return outL;
    }
    const uint64_t tapId = targetDoc.addNode(registry, "util.scope_tap", x, y, false);
    const uint64_t outId = targetDoc.addNode(registry, "core.audio_out", x + 170.0f, y, false);
    safeSetSp(targetDoc, outId, "gain", masterGain);
    connectAudioPair(targetDoc, registry, srcNodeId, tapId);
    connectAudioPair(targetDoc, registry, tapId, outId);
    plan.scopeTapId = tapId;
    plan.masterOutId = outId;
    return outId;
}

void buildSimpleVoiceExciter(
    PatchDocument& voiceDoc, const nodes::NodeRegistry& registry,
    bool pluckExciter, float cutoffHz, float decaySec, float sustain)
{
    const uint64_t vi = voiceDoc.addNode(registry, "poly.voice_info", 40.0f, 80.0f, false);
    const std::string oscType = (pluckExciter && registry.find("inst.karplus_pro") != nullptr)
        ? "inst.karplus_pro" : "osc.basic";
    const uint64_t osc = voiceDoc.addNode(registry, oscType, 220.0f, 70.0f, false);
    connectNodes(voiceDoc, registry, vi, "pitchCv", core::SignalType::CV, osc, "pitchCv");
    if (oscType == "inst.karplus_pro") {
        connectNodes(voiceDoc, registry, vi, "gateCv", core::SignalType::CV, osc, "trigCv");
        safeSetSp(voiceDoc, osc, "damp", 0.30f);
        safeSetSp(voiceDoc, osc, "decay", 0.992f);
    } else {
        safeSetSp(voiceDoc, osc, "waveform", 2.0f);
        safeSetSp(voiceDoc, osc, "level", 0.78f);
    }
    const uint64_t flt = voiceDoc.addNode(registry, "flt.svf", 420.0f, 70.0f, false);
    safeSetSp(voiceDoc, flt, "cutoffHz", cutoffHz);
    safeSetSp(voiceDoc, flt, "resonance", 0.25f);
    connectNodes(voiceDoc, registry, osc, "", core::SignalType::Audio, flt, "in");

    const uint64_t adsr = voiceDoc.addNode(registry, "mod.adsr", 420.0f, 220.0f, false);
    safeSetSp(voiceDoc, adsr, "attack", pluckExciter ? 0.002f : 0.012f);
    safeSetSp(voiceDoc, adsr, "decay", decaySec);
    safeSetSp(voiceDoc, adsr, "sustain", sustain);
    safeSetSp(voiceDoc, adsr, "release", std::max(0.14f, decaySec * 0.8f));
    connectNodes(voiceDoc, registry, vi, "gateCv", core::SignalType::CV, adsr, "gateCv");

    const uint64_t vca = voiceDoc.addNode(registry, "util.gain", 640.0f, 70.0f, false);
    safeSetSp(voiceDoc, vca, "gain", 0.0f);
    connectNodes(voiceDoc, registry, flt, "out", core::SignalType::Audio, vca, "in");
    connectNodes(voiceDoc, registry, adsr, "envOut", core::SignalType::CV, vca, "modCv");

    const uint64_t pOut = voiceDoc.addNode(registry, "poly.audio_out", 840.0f, 70.0f, false);
    connectAudioPair(voiceDoc, registry, vca, pOut);
}

const std::string& pickDatitProgram(size_t idx, std::string& outTitle)
{
    static const std::array<std::pair<const char*, const char*>, 3> kProgs = {{
        {"Wavefolder Core", R"(@name "Lab Wavefolder Core";
@category "Distortion";

in inL: audio;
in inR: audio;
in cv1: cv;
in cv2: cv;
out outL: audio;
out outR: audio;
param drive(min=1.0, max=8.0, default=2.6);
param bias(min=-0.35, max=0.35, default=0.06);
param tone(min=0.08, max=0.95, default=0.58);
history lpL: float = 0.0;
history lpR: float = 0.0;

sample {
    let g = drive + max(0.0, cv1) * 1.5;
    let wL = sin(tanh((inL + bias) * g) * 3.14159);
    let wR = sin(tanh((inR + bias) * g) * 3.14159);
    let fL = prev(lpL) + tone * (wL - prev(lpL));
    let fR = prev(lpR) + tone * (wR - prev(lpR));
    lpL = clamp(fL, -2.0, 2.0);
    lpR = clamp(fR, -2.0, 2.0);
    outL = lpL * 0.72;
    outR = lpR * 0.72;
}
)"},
        {"Z^-1 Resonator", R"(@name "Lab Z^-1 Resonator";
@category "Filter";

in inL: audio;
in inR: audio;
in cv1: cv;
in cv2: cv;
out outL: audio;
out outR: audio;
param cutoff(min=80.0, max=14000.0, default=1800.0, skew=0.35, unit="Hz");
param res(min=0.0, max=0.72, default=0.36);
param drive(min=0.6, max=3.5, default=1.4);
history zL: float = 0.0;
history zR: float = 0.0;
state g: float = 0.22;

control {
    let fc = clamp(cutoff, 60.0, NYQUIST * 0.85);
    g = 1.0 - exp(-TAU * fc * INV_SR);
}

sample {
    let sL = tanh(inL * drive);
    let sR = tanh(inR * drive);
    let hpL = sL - prev(zL) * (1.0 + res * 0.55);
    let hpR = sR - prev(zR) * (1.0 + res * 0.55);
    zL = clamp(prev(zL) + g * hpL, -2.5, 2.5);
    zR = clamp(prev(zR) + g * hpR, -2.5, 2.5);
    outL = zL * 0.82;
    outR = zR * 0.82;
}
)"},
        {"Harmonic Saturator", R"(@name "Lab Harmonic Saturator";
@category "Saturation";

in inL: audio;
in inR: audio;
in cv1: cv;
in cv2: cv;
out outL: audio;
out outR: audio;
param amount(min=0.5, max=6.0, default=2.2);
param warmth(min=0.1, max=0.95, default=0.55);
param mix(min=0.0, max=1.0, default=0.78);
history lpL: float = 0.0;
history lpR: float = 0.0;

sample {
    let wetL = tanh(inL * amount) + 0.14 * sin(inL * 4.5);
    let wetR = tanh(inR * amount) + 0.14 * sin(inR * 4.5);
    lpL = clamp(prev(lpL) + warmth * (wetL - prev(lpL)), -2.0, 2.0);
    lpR = clamp(prev(lpR) + warmth * (wetR - prev(lpR)), -2.0, 2.0);
    outL = inL * (1.0 - mix) + lpL * mix * 0.85;
    outR = inR * (1.0 - mix) + lpR * mix * 0.85;
}
)"}
    }};
    static const std::array<std::string, 3> kSources = {
        kProgs[0].second, kProgs[1].second, kProgs[2].second
    };
    const size_t pick = idx % kProgs.size();
    outTitle = kProgs[pick].first;
    return kSources[pick];
}

} // namespace

void buildLabDrumKitGraph(
    PatchDocument& targetDoc, const LabRecipe& recipe, LabPlannedVoiceAndFx& plan,
    LabSectionRngs& rngs, const nodes::NodeRegistry& registry,
    bool isInsideSubgraph, float ox, float oy)
{
    std::uniform_real_distribution<float> uf(0.0f, 1.0f);
    plan.chosenFlavour = pickPrimaryFlavour(recipe, rngs.osc, "Analog");
    plan.generatedTitle = recipe.computeDisplayTitle(plan.chosenFlavour, LabSourceType::Auto);
    plan.voices = 4;
    const float cNorm = std::clamp(static_cast<float>(recipe.instrumentComplexity) / 100.0f, 0.0f, 1.0f);

    const uint64_t midiId = targetDoc.addNode(registry, "core.midi_in", ox + 30.0f, oy + 90.0f, false);
    const uint64_t m2cv = targetDoc.addNode(registry, "midi.note_to_cv", ox + 200.0f, oy + 90.0f, false);
    connectNodes(targetDoc, registry, midiId, "midiOut", core::SignalType::Midi, m2cv, "midiIn");

    if ((recipe.autoPlayClock || cNorm >= 0.55f)
        && registry.find("seq.master_clock") != nullptr && registry.find("seq.drum_grid8") != nullptr) {
        const uint64_t clk = targetDoc.addNode(registry, "seq.master_clock", ox + 30.0f, oy + 230.0f, false);
        safeSetSp(targetDoc, clk, "bpmOrRatio", 118.0f + uf(rngs.mod) * 18.0f);
        const uint64_t grid = targetDoc.addNode(registry, "seq.drum_grid8", ox + 190.0f, oy + 230.0f, false);
        safeSetSp(targetDoc, grid, "rateDiv", 4.0f);
        safeSetSp(targetDoc, grid, "length", 16.0f);
        connectNodes(targetDoc, registry, clk, "trigOut", core::SignalType::CV, grid, "clockIn");
        connectNodes(targetDoc, registry, grid, "midiOut", core::SignalType::Midi, m2cv, "midiIn");
    }

    const uint64_t kick = targetDoc.addNode(registry, "inst.drum_kick", ox + 400.0f, oy + 20.0f, false);
    const float kTune = 46.0f + uf(rngs.osc) * 26.0f;
    const float kDec = 180.0f + uf(rngs.env) * 220.0f;
    safeSetSp(targetDoc, kick, "tuneHz", kTune);
    safeSetSp(targetDoc, kick, "decayMs", kDec);
    safeSetSp(targetDoc, kick, "tone", 0.55f + uf(rngs.osc) * 0.35f);
    connectNodes(targetDoc, registry, m2cv, "gateCv", core::SignalType::CV, kick, "trigCv");
    plan.panelKnobs.push_back({kick, "inst.drum_kick", "tuneHz", "Kick Tune", "Kick", kTune});
    plan.panelKnobs.push_back({kick, "inst.drum_kick", "decayMs", "Kick Decay", "Kick", kDec});

    const uint64_t snare = targetDoc.addNode(registry, "inst.drum_snare", ox + 400.0f, oy + 145.0f, false);
    const float sTune = 165.0f + uf(rngs.osc) * 90.0f;
    const float sTone = 0.45f + uf(rngs.filter) * 0.45f;
    safeSetSp(targetDoc, snare, "tuneHz", sTune);
    safeSetSp(targetDoc, snare, "decayMs", 140.0f + uf(rngs.env) * 140.0f);
    safeSetSp(targetDoc, snare, "tone", sTone);
    connectNodes(targetDoc, registry, m2cv, "gateCv", core::SignalType::CV, snare, "trigCv");
    plan.panelKnobs.push_back({snare, "inst.drum_snare", "tuneHz", "Snare Tune", "Snare", sTune});
    plan.panelKnobs.push_back({snare, "inst.drum_snare", "tone", "Snare Snap", "Snare", sTone});

    const uint64_t hat = targetDoc.addNode(registry, "inst.drum_hihat", ox + 400.0f, oy + 270.0f, false);
    const float hDec = 45.0f + uf(rngs.env) * 95.0f;
    safeSetSp(targetDoc, hat, "tuneHz", 420.0f + uf(rngs.osc) * 280.0f);
    safeSetSp(targetDoc, hat, "decayMs", hDec);
    safeSetSp(targetDoc, hat, "tone", 0.65f);
    connectNodes(targetDoc, registry, m2cv, "gateCv", core::SignalType::CV, hat, "trigCv");
    plan.panelKnobs.push_back({hat, "inst.drum_hihat", "decayMs", "Hat Decay", "Hi-Hat", hDec});

    const uint64_t mix = targetDoc.addNode(registry, "util.mixer4", ox + 620.0f, oy + 130.0f, false);
    connectNodes(targetDoc, registry, kick, "out", core::SignalType::Audio, mix, "in1");
    connectNodes(targetDoc, registry, snare, "out", core::SignalType::Audio, mix, "in2");
    connectNodes(targetDoc, registry, hat, "out", core::SignalType::Audio, mix, "in3");

    if (cNorm >= 0.45f && registry.find("inst.modal_perc") != nullptr) {
        const uint64_t perc = targetDoc.addNode(registry, "inst.modal_perc", ox + 400.0f, oy + 390.0f, false);
        const float dec = 0.45f + uf(rngs.env) * 0.9f;
        safeSetSp(targetDoc, perc, "geometry", static_cast<float>(rngs.osc() % 4u));
        safeSetSp(targetDoc, perc, "decay", dec);
        connectNodes(targetDoc, registry, m2cv, "pitchCv", core::SignalType::CV, perc, "pitchCv");
        connectNodes(targetDoc, registry, m2cv, "gateCv", core::SignalType::CV, perc, "trigCv");
        connectNodes(targetDoc, registry, perc, "out", core::SignalType::Audio, mix, "in4");
        plan.panelKnobs.push_back({perc, "inst.modal_perc", "decay", "Perc Ring", "Modal Perc", dec});
    }

    if (isInsideSubgraph) {
        addRootOutputBridge(targetDoc, registry, plan, mix, true, ox + 860.0f, oy + 130.0f);
        return;
    }

    const uint64_t tap = targetDoc.addNode(registry, "util.scope_tap", ox + 1080.0f, oy + 130.0f, false);
    const uint64_t out = targetDoc.addNode(registry, "core.audio_out", ox + 1250.0f, oy + 130.0f, false);
    safeSetSp(targetDoc, out, "gain", 0.78f);
    plan.scopeTapId = tap;
    plan.masterOutId = out;

    LabRecipe fxBridge = recipe;
    fxBridge.fxComplexity = std::max(32, recipe.fxComplexity);
    if (fxBridge.explicitFxStageIds.empty())
        fxBridge.explicitFxStageIds = {"fx.tape_sat", "fx.transient_shaper", "fx.compressor"};
    buildLabFxChainGraph(targetDoc, fxBridge, plan, rngs.fx, registry, mix, tap, recipe.wrapFxInSubgraph, ox + 790.0f, oy + 130.0f);
    connectAudioPair(targetDoc, registry, tap, out);
    plan.panelKnobs.push_back({out, "core.audio_out", "gain", "Master", "Master", 0.78f});
}

void buildLabMidiFxGraph(
    PatchDocument& targetDoc, const LabRecipe& recipe, LabPlannedVoiceAndFx& plan,
    LabSectionRngs& rngs, const nodes::NodeRegistry& registry,
    bool isInsideSubgraph, float ox, float oy)
{
    std::uniform_real_distribution<float> uf(0.0f, 1.0f);
    plan.chosenFlavour = pickPrimaryFlavour(recipe, rngs.osc, "Generative");
    plan.generatedTitle = recipe.computeDisplayTitle(plan.chosenFlavour, LabSourceType::Auto);
    plan.voices = 8;
    const float cNorm = std::clamp(static_cast<float>(recipe.instrumentComplexity) / 100.0f, 0.0f, 1.0f);

    static constexpr const char* kGenPool[] = {"midi.arp_pro", "midi.euclidean_midi", "midi.turing_machine", "midi.markov_melody"};
    const char* genType = kGenPool[rngs.osc() % 4u];
    if (registry.find(genType) == nullptr) genType = "midi.arp_pro";

    const uint64_t midiIn = targetDoc.addNode(registry, "core.midi_in", ox + 30.0f, oy + 90.0f, false);
    const uint64_t genId = targetDoc.addNode(registry, genType, ox + 210.0f, oy + 90.0f, false);
    const float stepsVal = 8.0f + static_cast<float>(rngs.osc() % 9u);
    const float probVal = 0.45f + uf(rngs.mod) * 0.45f;
    safeSetSp(targetDoc, genId, "rateOrSteps", stepsVal);
    safeSetSp(targetDoc, genId, "probOrRule", probVal);
    safeSetSp(targetDoc, genId, "rootNote", 60.0f);
    safeSetSp(targetDoc, genId, "pulsesOrOct", 5.0f);
    connectNodes(targetDoc, registry, midiIn, "midiOut", core::SignalType::Midi, genId, "midiIn");
    plan.panelKnobs.push_back({genId, genType, "rateOrSteps", "Rate / Steps", "MIDI Gen", stepsVal});
    plan.panelKnobs.push_back({genId, genType, "probOrRule", "Prob / Lock", "MIDI Gen", probVal});

    uint64_t tailMidi = genId;
    if (registry.find("midi.chord") != nullptr) {
        const uint64_t chord = targetDoc.addNode(registry, "midi.chord", ox + 400.0f, oy + 90.0f, false);
        const float shp = static_cast<float>(rngs.osc() % 4u);
        safeSetSp(targetDoc, chord, "shape", shp);
        connectNodes(targetDoc, registry, tailMidi, "midiOut", core::SignalType::Midi, chord, "midiIn");
        plan.panelKnobs.push_back({chord, "midi.chord", "shape", "Chord Shape", "Harmony", shp});
        tailMidi = chord;
    }
    if (registry.find("midi.scale_filter") != nullptr) {
        const uint64_t sc = targetDoc.addNode(registry, "midi.scale_filter", ox + 580.0f, oy + 90.0f, false);
        const float scl = static_cast<float>(rngs.filter() % 3u);
        safeSetSp(targetDoc, sc, "scale", scl);
        connectNodes(targetDoc, registry, tailMidi, "midiOut", core::SignalType::Midi, sc, "midiIn");
        plan.panelKnobs.push_back({sc, "midi.scale_filter", "scale", "Scale", "Harmony", scl});
        tailMidi = sc;
    }
    if (cNorm >= 0.35f) {
        const char* grv = (rngs.mod() % 2u == 0u) ? "midi.strum_engine" : "midi.swing_humanize";
        if (registry.find(grv) != nullptr) {
            const uint64_t gId = targetDoc.addNode(registry, grv, ox + 760.0f, oy + 90.0f, false);
            const float amt = 0.25f + uf(rngs.mod) * 0.55f;
            safeSetSp(targetDoc, gId, "timeMs", 60.0f + uf(rngs.mod) * 140.0f);
            safeSetSp(targetDoc, gId, "amount", amt);
            connectNodes(targetDoc, registry, tailMidi, "midiOut", core::SignalType::Midi, gId, "midiIn");
            plan.panelKnobs.push_back({gId, grv, "amount", "Groove", "Groove", amt});
            tailMidi = gId;
        }
    }

    if (registry.find("core.midi_out") != nullptr) {
        const uint64_t midiOut = targetDoc.addNode(registry, "core.midi_out", ox + 940.0f, oy + 30.0f, false);
        connectNodes(targetDoc, registry, tailMidi, "midiOut", core::SignalType::Midi, midiOut, "midiIn");
    }

    // Audition synth so Standalone & Acoustic Sanity Gate produce immediate musical audio!
    const uint64_t polyId = targetDoc.addNode(registry, "mod.poly_module", ox + 940.0f, oy + 140.0f, false);
    safeSetSp(targetDoc, polyId, "voices", 8.0f);
    safeSetSp(targetDoc, polyId, "gain", 0.72f);
    if (auto* pn = targetDoc.findNode(polyId)) {
        pn->label = "MIDI Audition Synth";
        if (!pn->subgraph) pn->subgraph = std::make_unique<PatchDocument>();
        pn->subgraph->clear(false);
        buildSimpleVoiceExciter(*pn->subgraph, registry, false, 2400.0f, 0.24f, 0.52f);
    }
    connectNodes(targetDoc, registry, tailMidi, "midiOut", core::SignalType::Midi, polyId, "midiIn");
    const uint64_t outId = addRootOutputBridge(targetDoc, registry, plan, polyId, isInsideSubgraph, ox + 1140.0f, oy + 140.0f, 0.72f);
    if (!isInsideSubgraph)
        plan.panelKnobs.push_back({outId, "core.audio_out", "gain", "Monitor", "Master", 0.72f});
}

void buildLabGranularGraph(
    PatchDocument& targetDoc, const LabRecipe& recipe, LabPlannedVoiceAndFx& plan,
    LabSectionRngs& rngs, const nodes::NodeRegistry& registry,
    bool isInsideSubgraph, float ox, float oy)
{
    std::uniform_real_distribution<float> uf(0.0f, 1.0f);
    plan.chosenFlavour = pickPrimaryFlavour(recipe, rngs.osc, "Dreamy");
    plan.generatedTitle = recipe.computeDisplayTitle(plan.chosenFlavour, LabSourceType::Auto);
    plan.voices = (recipe.voices != LabVoicesChoice::Auto)
        ? std::clamp<uint32_t>(static_cast<uint32_t>(recipe.voices), 1u, core::kMaxPolyVoices) : 16u;
    const float cNorm = std::clamp(static_cast<float>(recipe.instrumentComplexity) / 100.0f, 0.0f, 1.0f);

    const uint64_t midiId = targetDoc.addNode(registry, "core.midi_in", ox + 30.0f, oy + 90.0f, false);
    const uint64_t polyId = targetDoc.addNode(registry, "mod.poly_module", ox + 210.0f, oy + 90.0f, false);
    safeSetSp(targetDoc, polyId, "voices", static_cast<float>(plan.voices));
    safeSetSp(targetDoc, polyId, "gain", 0.80f);

    if (auto* pn = targetDoc.findNode(polyId)) {
        pn->label = plan.generatedTitle;
        if (!pn->subgraph) pn->subgraph = std::make_unique<PatchDocument>();
        pn->subgraph->clear(false);
        auto& v = *pn->subgraph;
        const uint64_t vi = v.addNode(registry, "poly.voice_info", 40.0f, 80.0f, false);
        const std::string srcType = registry.find("osc.granular") != nullptr ? "osc.granular" : "osc.wavetable";
        const uint64_t gran = v.addNode(registry, srcType, 220.0f, 70.0f, false);
        connectNodes(v, registry, vi, "pitchCv", core::SignalType::CV, gran, "pitchCv");
        const float pos = 0.2f + uf(rngs.osc) * 0.55f;
        const float dens = 14.0f + uf(rngs.osc) * 32.0f;
        safeSetSp(v, gran, "position", pos);
        safeSetSp(v, gran, "density", dens);
        safeSetSp(v, gran, "sizeSec", 0.08f + uf(rngs.osc) * 0.16f);
        plan.panelKnobs.push_back({gran, srcType, "position", "Scan Pos", "Oscillator", pos});
        plan.panelKnobs.push_back({gran, srcType, "density", "Density", "Oscillator", dens});

        if (registry.find("mod.lfo") != nullptr) {
            const uint64_t lfo = v.addNode(registry, "mod.lfo", 220.0f, 220.0f, false);
            safeSetSp(v, lfo, "rateHz", 0.18f + uf(rngs.mod) * 0.55f);
            safeSetSp(v, lfo, "depth", 0.35f);
            connectNodes(v, registry, lfo, "out", core::SignalType::CV, gran, "posCv");
            plan.panelKnobs.push_back({lfo, "mod.lfo", "rateHz", "Drift Rate", "Modulation", 0.28f});
        }

        const std::string fltType = (recipe.filterFamily == LabFilterFamily::MoogLadder) ? "flt.moog_ladder_nl"
            : ((recipe.filterFamily == LabFilterFamily::OberheimSem) ? "flt.oberheim_sem" : "flt.svf");
        const uint64_t flt = v.addNode(registry, fltType, 430.0f, 70.0f, false);
        const float fc = 1400.0f + uf(rngs.filter) * 3200.0f;
        safeSetSp(v, flt, "cutoffHz", fc);
        safeSetSp(v, flt, "resonance", 0.28f + uf(rngs.filter) * 0.28f);
        connectNodes(v, registry, gran, "", core::SignalType::Audio, flt, "in");
        plan.panelKnobs.push_back({flt, fltType, "cutoffHz", "Cutoff", "Filter", fc});

        const uint64_t adsr = v.addNode(registry, "mod.adsr", 430.0f, 220.0f, false);
        const float att = 0.08f + uf(rngs.env) * 0.35f;
        const float rel = 0.45f + uf(rngs.env) * 1.15f;
        safeSetSp(v, adsr, "attack", att);
        safeSetSp(v, adsr, "decay", 0.65f);
        safeSetSp(v, adsr, "sustain", 0.82f);
        safeSetSp(v, adsr, "release", rel);
        connectNodes(v, registry, vi, "gateCv", core::SignalType::CV, adsr, "gateCv");
        plan.ampAdsrId = adsr;
        plan.panelKnobs.push_back({adsr, "mod.adsr", "attack", "Swell", "Amp Env", att});
        plan.panelKnobs.push_back({adsr, "mod.adsr", "release", "Release", "Amp Env", rel});

        const uint64_t vca = v.addNode(registry, "util.gain", 640.0f, 70.0f, false);
        safeSetSp(v, vca, "gain", 0.0f);
        connectNodes(v, registry, flt, "out", core::SignalType::Audio, vca, "in");
        connectNodes(v, registry, adsr, "envOut", core::SignalType::CV, vca, "modCv");
        const uint64_t pOut = v.addNode(registry, "poly.audio_out", 840.0f, 70.0f, false);
        connectAudioPair(v, registry, vca, pOut);
    }
    connectNodes(targetDoc, registry, midiId, "midiOut", core::SignalType::Midi, polyId, "midiIn");

    if (isInsideSubgraph) {
        addRootOutputBridge(targetDoc, registry, plan, polyId, true, ox + 780.0f, oy + 90.0f);
        return;
    }

    const uint64_t tap = targetDoc.addNode(registry, "util.scope_tap", ox + 1060.0f, oy + 90.0f, false);
    const uint64_t out = targetDoc.addNode(registry, "core.audio_out", ox + 1230.0f, oy + 90.0f, false);
    safeSetSp(targetDoc, out, "gain", 0.84f);
    plan.scopeTapId = tap;
    plan.masterOutId = out;

    LabRecipe fxBridge = recipe;
    if (fxBridge.explicitFxStageIds.empty()) {
        fxBridge.explicitFxStageIds = (cNorm >= 0.55f)
            ? std::vector<std::string>{"fx.granular_clouds", "fx.spectral_morph", "fx.shimmer_fdn"}
            : std::vector<std::string>{"fx.granular_clouds", "fx.shimmer_fdn"};
    }
    buildLabFxChainGraph(targetDoc, fxBridge, plan, rngs.fx, registry, polyId, tap, recipe.wrapFxInSubgraph, ox + 450.0f, oy + 90.0f);
    connectAudioPair(targetDoc, registry, tap, out);
    plan.panelKnobs.push_back({out, "core.audio_out", "gain", "Volume", "Master", 0.84f});
}

void buildLabMasteringGraph(
    PatchDocument& targetDoc, const LabRecipe& recipe, LabPlannedVoiceAndFx& plan,
    LabSectionRngs& rngs, const nodes::NodeRegistry& registry,
    bool isInsideSubgraph, float ox, float oy)
{
    std::uniform_real_distribution<float> uf(0.0f, 1.0f);
    plan.chosenFlavour = pickPrimaryFlavour(recipe, rngs.osc, "Transparent");
    plan.generatedTitle = recipe.computeDisplayTitle(plan.chosenFlavour, LabSourceType::Auto);
    plan.voices = 1;
    const float cNorm = std::clamp(static_cast<float>(recipe.fxComplexity) / 100.0f, 0.0f, 1.0f);

    const uint64_t inNode = targetDoc.addNode(registry, "core.audio_in", ox + 40.0f, oy + 100.0f, false);
    uint64_t prev = inNode;

    if (registry.find("flt.dynamic_eq_24") != nullptr && cNorm < 0.80f) {
        const uint64_t eq = targetDoc.addNode(registry, "flt.dynamic_eq_24", ox + 220.0f, oy + 100.0f, false);
        safeSetSp(targetDoc, eq, "b0_en", 1.0f); safeSetSp(targetDoc, eq, "b0_type", 1.0f);
        safeSetSp(targetDoc, eq, "b0_freq", 85.0f); safeSetSp(targetDoc, eq, "b0_gain", 1.0f + uf(rngs.filter) * 1.2f);
        safeSetSp(targetDoc, eq, "b1_en", 1.0f); safeSetSp(targetDoc, eq, "b1_type", 0.0f);
        safeSetSp(targetDoc, eq, "b1_freq", 2800.0f); safeSetSp(targetDoc, eq, "b1_gain", 0.6f + uf(rngs.filter) * 1.0f);
        safeSetSp(targetDoc, eq, "b2_en", 1.0f); safeSetSp(targetDoc, eq, "b2_type", 2.0f);
        safeSetSp(targetDoc, eq, "b2_freq", 11000.0f); safeSetSp(targetDoc, eq, "b2_gain", 1.2f + uf(rngs.filter) * 1.4f);
        connectAudioPair(targetDoc, registry, prev, eq);
        plan.hasDynamicEq = true;
        plan.dynamicEqId = eq;
        plan.panelKnobs.push_back({eq, "flt.dynamic_eq_24", "outGain", "EQ Trim", "Mastering EQ", 0.0f});
        prev = eq;
    } else if (registry.find("flt.linear_phase_eq") != nullptr) {
        const uint64_t eq = targetDoc.addNode(registry, "flt.linear_phase_eq", ox + 220.0f, oy + 100.0f, false);
        connectAudioPair(targetDoc, registry, prev, eq);
        plan.panelKnobs.push_back({eq, "flt.linear_phase_eq", "lowGainDb", "Low Shelf", "Mastering EQ", 0.5f});
        plan.panelKnobs.push_back({eq, "flt.linear_phase_eq", "highGainDb", "Air Shelf", "Mastering EQ", 1.0f});
        prev = eq;
    }

    if (registry.find("fx.multiband_comp") != nullptr) {
        const uint64_t mb = targetDoc.addNode(registry, "fx.multiband_comp", ox + 430.0f, oy + 100.0f, false);
        const float th = -22.0f + uf(rngs.fx) * 10.0f;
        safeSetSp(targetDoc, mb, "threshDb", th);
        safeSetSp(targetDoc, mb, "ratio", 2.5f + uf(rngs.fx) * 2.5f);
        safeSetSp(targetDoc, mb, "makeupDb", 1.5f);
        connectAudioPair(targetDoc, registry, prev, mb);
        plan.fxStageNodes.emplace_back("Multiband", mb);
        plan.panelKnobs.push_back({mb, "fx.multiband_comp", "threshDb", "MB Thresh", "Multiband", th});
        plan.panelKnobs.push_back({mb, "fx.multiband_comp", "makeupDb", "MB Makeup", "Multiband", 1.5f});
        prev = mb;
    }

    if (registry.find("fx.stereo_enhancer") != nullptr) {
        const uint64_t st = targetDoc.addNode(registry, "fx.stereo_enhancer", ox + 640.0f, oy + 100.0f, false);
        const float amt = 0.35f + uf(rngs.fx) * 0.35f;
        safeSetSp(targetDoc, st, "amount", amt);
        connectAudioPair(targetDoc, registry, prev, st);
        plan.panelKnobs.push_back({st, "fx.stereo_enhancer", "amount", "Width", "Stereo", amt});
        prev = st;
    }

    if (registry.find("fx.brickwall_limiter") != nullptr) {
        const uint64_t lim = targetDoc.addNode(registry, "fx.brickwall_limiter", ox + 840.0f, oy + 100.0f, false);
        safeSetSp(targetDoc, lim, "ceilingDb", -0.3f);
        safeSetSp(targetDoc, lim, "gainDb", 2.0f + uf(rngs.fx) * 3.0f);
        connectAudioPair(targetDoc, registry, prev, lim);
        plan.fxStageNodes.emplace_back("Limiter", lim);
        plan.panelKnobs.push_back({lim, "fx.brickwall_limiter", "ceilingDb", "Ceiling", "Limiter", -0.3f});
        plan.panelKnobs.push_back({lim, "fx.brickwall_limiter", "gainDb", "Input Drive", "Limiter", 2.5f});
        prev = lim;
    }

    const uint64_t outId = addRootOutputBridge(targetDoc, registry, plan, prev, isInsideSubgraph, ox + 1040.0f, oy + 100.0f, 0.90f);
    if (!isInsideSubgraph)
        plan.panelKnobs.push_back({outId, "core.audio_out", "gain", "Output", "Master", 0.90f});
}

void buildLabZdfPhysicalGraph(
    PatchDocument& targetDoc, const LabRecipe& recipe, LabPlannedVoiceAndFx& plan,
    LabSectionRngs& rngs, const nodes::NodeRegistry& registry,
    bool isInsideSubgraph, float ox, float oy)
{
    std::uniform_real_distribution<float> uf(0.0f, 1.0f);
    plan.chosenFlavour = pickPrimaryFlavour(recipe, rngs.osc, "Physical");
    plan.generatedTitle = recipe.computeDisplayTitle(plan.chosenFlavour, LabSourceType::Auto);
    plan.voices = (recipe.voices != LabVoicesChoice::Auto)
        ? std::clamp<uint32_t>(static_cast<uint32_t>(recipe.voices), 1u, core::kMaxPolyVoices) : 8u;

    const bool useDatit = (recipe.instrumentComplexity >= 65)
        || (recipe.source == LabSourceType::WestCoast)
        || (registry.find("mod.zdf_subgraph") == nullptr);

    const uint64_t midiId = targetDoc.addNode(registry, "core.midi_in", ox + 30.0f, oy + 100.0f, false);
    const uint64_t polyId = targetDoc.addNode(registry, "mod.poly_module", ox + 210.0f, oy + 100.0f, false);
    safeSetSp(targetDoc, polyId, "voices", static_cast<float>(plan.voices));
    safeSetSp(targetDoc, polyId, "gain", 0.78f);
    if (auto* pn = targetDoc.findNode(polyId)) {
        pn->label = useDatit ? "Datit Exciter" : "ZDF Exciter";
        if (!pn->subgraph) pn->subgraph = std::make_unique<PatchDocument>();
        pn->subgraph->clear(false);
        buildSimpleVoiceExciter(*pn->subgraph, registry, !useDatit, 2600.0f + uf(rngs.filter) * 1400.0f,
                                0.22f + uf(rngs.env) * 0.28f, useDatit ? 0.65f : 0.15f);
    }
    connectNodes(targetDoc, registry, midiId, "midiOut", core::SignalType::Midi, polyId, "midiIn");

    uint64_t prev = polyId;
    if (useDatit && registry.find("datit.vm") != nullptr) {
        std::string progTitle;
        const std::string& src = pickDatitProgram(rngs.osc(), progTitle);
        const uint64_t vmId = targetDoc.addNode(registry, "datit.vm", ox + 460.0f, oy + 100.0f, false);
        if (auto* dn = targetDoc.findNode(vmId)) {
            dn->label = progTitle;
            const auto fe = core::datit::DatitCompilerFrontend::compileSource(src);
            if (fe.success) {
                dn->state["source"] = src;
                if (dn->processor) {
                    dn->processor->setProgramSource(src);
                    const auto params = dn->processor->getParameters();
                    for (size_t i = 0; i < params.size() && i < 3; ++i) {
                        safeSetSp(targetDoc, vmId, "p" + std::to_string(i), params[i].defaultValue);
                        plan.panelKnobs.push_back({vmId, "datit.vm", "p" + std::to_string(i),
                            params[i].displayName, "Datit Core", params[i].defaultValue});
                    }
                }
            }
        }
        connectAudioPair(targetDoc, registry, prev, vmId);
        prev = vmId;
    } else if (registry.find("mod.zdf_subgraph") != nullptr) {
        const uint64_t zdfId = targetDoc.addNode(registry, "mod.zdf_subgraph", ox + 460.0f, oy + 100.0f, false);
        safeSetSp(targetDoc, zdfId, "oversample", 1.0f);
        safeSetSp(targetDoc, zdfId, "dcBlock", 1.0f);
        safeSetSp(targetDoc, zdfId, "dryWet", 0.85f);
        if (auto* zn = targetDoc.findNode(zdfId)) {
            zn->label = "Z^-1 Feedback Core";
            if (!zn->subgraph) zn->subgraph = std::make_unique<PatchDocument>();
            auto& z = *zn->subgraph;
            z.clear(false);
            const uint64_t zIn = z.addNode(registry, "core.audio_in", 40.0f, 100.0f, false);
            const uint64_t zFlt = z.addNode(registry, "flt.svf", 240.0f, 100.0f, false);
            const float fc = 900.0f + uf(rngs.filter) * 2400.0f;
            safeSetSp(z, zFlt, "cutoffHz", fc);
            safeSetSp(z, zFlt, "resonance", 0.35f + uf(rngs.filter) * 0.25f);
            const uint64_t zFb = z.addNode(registry, "util.gain", 420.0f, 200.0f, false);
            safeSetSp(z, zFb, "gain", 0.45f + uf(rngs.mod) * 0.14f); // Strictly < 0.65 for rock-solid ZDF stability!
            const uint64_t zOut = z.addNode(registry, "core.audio_out", 580.0f, 100.0f, false);
            connectNodes(z, registry, zIn, "outL", core::SignalType::Audio, zFlt, "in");
            connectNodes(z, registry, zFlt, "out", core::SignalType::Audio, zFb, "in");
            connectNodes(z, registry, zFb, "out", core::SignalType::Audio, zFlt, "in");
            connectNodes(z, registry, zFlt, "out", core::SignalType::Audio, zOut, "inL");
            connectNodes(z, registry, zFlt, "out", core::SignalType::Audio, zOut, "inR");
        }
        connectAudioPair(targetDoc, registry, prev, zdfId);
        plan.panelKnobs.push_back({zdfId, "mod.zdf_subgraph", "dryWet", "ZDF Mix", "ZDF Core", 0.85f});
        prev = zdfId;
    }

    if (!isInsideSubgraph && registry.find("fx.plate_reverb") != nullptr) {
        const uint64_t rev = targetDoc.addNode(registry, "fx.plate_reverb", ox + 700.0f, oy + 100.0f, false);
        safeSetSp(targetDoc, rev, "size", 0.62f);
        safeSetSp(targetDoc, rev, "mix", 0.30f);
        connectAudioPair(targetDoc, registry, prev, rev);
        plan.panelKnobs.push_back({rev, "fx.plate_reverb", "mix", "Space", "FX: Plate Verb", 0.30f});
        prev = rev;
    }

    const uint64_t outId = addRootOutputBridge(targetDoc, registry, plan, prev, isInsideSubgraph, ox + 920.0f, oy + 100.0f, 0.84f);
    if (!isInsideSubgraph)
        plan.panelKnobs.push_back({outId, "core.audio_out", "gain", "Volume", "Master", 0.84f});
}

} // namespace plugit::model::detail
