#include "plugit/model/AssistEngine.h"
#include "PatchBuilderHelper.h"
#include "plugit/core/datit/DatitCompilerFrontend.h"
#include "plugit/model/McpDocsIndex.h"
#include "plugit/nodes/DatitLibraryNodes.h"
#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

namespace plugit::model::detail {

namespace {

std::string toLowerDatit(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (char c : s)
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

struct DatitVmProgramRecipe {
    std::string id;
    std::string title;
    std::string source;
    std::vector<std::pair<std::string, float>> knobLabelsAndDefaults; // maps to p0..p3 normalized
};

const DatitVmProgramRecipe& selectCustomVmRecipe(std::string_view lc)
{
    static const DatitVmProgramRecipe kWavefolderDrive = {
        "wavefolder_drive",
        "Datit Wavefolder Drive",
        R"(@name "Datit Wavefolder Drive";
@category "Distortion";
@oversample 2;

in inL: audio;
in inR: audio;
in cv1: cv;
in cv2: cv;
out outL: audio;
out outR: audio;
param drive(min=1.0, max=10.0, default=3.2);
param asym(min=-0.4, max=0.4, default=0.08);
param tone(min=0.05, max=0.95, default=0.55);
history lpL: float = 0.0;
history lpR: float = 0.0;

sample {
    let foldGain = drive + max(0.0, cv1) * 2.0;
    let wL = sin(tanh((inL + asym) * foldGain) * 3.14159);
    let wR = sin(tanh((inR + asym) * foldGain) * 3.14159);
    let fL = prev(lpL) + tone * (wL - prev(lpL));
    let fR = prev(lpR) + tone * (wR - prev(lpR));
    lpL = fL;
    lpR = fR;
    outL = fL * 0.72;
    outR = fR * 0.72;
}
)",
        {{"Drive", 0.35f}, {"Bias", 0.60f}, {"Tone", 0.58f}}
    };

    static const DatitVmProgramRecipe kOnePoleFilter = {
        "zdf_tone_filter",
        "Datit Z^-1 Tone Filter",
        R"(@name "Datit Z^-1 Tone Filter";
@category "Filter";

in inL: audio;
in inR: audio;
in cv1: cv;
in cv2: cv;
out outL: audio;
out outR: audio;
param cutoff(min=60.0, max=18000.0, default=2400.0, skew=0.35, unit="Hz");
param res(min=0.0, max=0.85, default=0.28);
param drive(min=0.5, max=4.0, default=1.25);
history zL: float = 0.0;
history zR: float = 0.0;
state g: float = 0.25;

control {
    let fc = clamp(cutoff, 40.0, NYQUIST * 0.9);
    g = 1.0 - exp(-TAU * fc * INV_SR);
}

sample {
    let satL = tanh(inL * drive);
    let satR = tanh(inR * drive);
    let hpL = satL - prev(zL) * (1.0 + res * 0.6);
    let hpR = satR - prev(zR) * (1.0 + res * 0.6);
    let lpL = prev(zL) + g * hpL;
    let lpR = prev(zR) + g * hpR;
    zL = clamp(lpL, -3.5, 3.5);
    zR = clamp(lpR, -3.5, 3.5);
    outL = zL * 0.85;
    outR = zR * 0.85;
}
)",
        {{"Cutoff", 0.48f}, {"Resonance", 0.32f}, {"Drive", 0.24f}}
    };

    static const DatitVmProgramRecipe kStereoRingDelay = {
        "ring_tape_echo",
        "Datit Ring Tape Echo",
        R"(@name "Datit Ring Tape Echo";
@category "Space";

in inL: audio;
in inR: audio;
in cv1: cv;
in cv2: cv;
out outL: audio;
out outR: audio;
param delayMs(min=20.0, max=600.0, default=185.0, unit="ms");
param feedback(min=0.0, max=0.82, default=0.44);
param modDepth(min=0.0, max=0.65, default=0.22);
buffer lineL[32768];
buffer lineR[32768];
history phase: float = 0.0;

sample {
    let smp = clamp(delayMs * 0.001 * SR, 8.0, 30000.0);
    let nextP = phase + 2.4 * INV_SR;
    phase = nextP - floor(nextP);
    let lfo = sin(phase * TAU);
    let dL = delay_read_cubic(lineL, smp + lfo * 14.0 * modDepth);
    let dR = delay_read_cubic(lineR, smp * 1.15 - lfo * 14.0 * modDepth);
    delay_write(lineL, inL + tanh(dR * feedback));
    delay_write(lineR, inR + tanh(dL * feedback));
    outL = lerp(inL, dL, 0.52);
    outR = lerp(inR, dR, 0.52);
}
)",
        {{"Time", 0.32f}, {"Feedback", 0.52f}, {"Wobble", 0.34f}}
    };

    if (lc.find("echo") != std::string::npos || lc.find("delay") != std::string::npos || lc.find("tape") != std::string::npos)
        return kStereoRingDelay;
    if (lc.find("filter") != std::string::npos || lc.find("lpf") != std::string::npos || lc.find("onepole") != std::string::npos)
        return kOnePoleFilter;
    return kWavefolderDrive;
}

std::string resolveBuiltInDatitModule(std::string_view lc, const nodes::NodeRegistry& registry)
{
    struct KeywordMap { const char* kw; const char* typeId; };
    static constexpr KeywordMap kDirectMap[] = {
        {"diode", "datit.diode_ladder"},
        {"sallen", "datit.sallen_key_lpf"},
        {"korg35", "datit.korg35_hpf"},
        {"allpass", "datit.allpass_disp"},
        {"vowel", "datit.vowel_formant"},
        {"formant", "datit.vowel_formant"},
        {"tilt", "datit.tilt_eq"},
        {"karplus", "datit.karplus_pluck"},
        {"pluck", "datit.karplus_pluck"},
        {"bell", "datit.pm_bell"},
        {"pm_bell", "datit.pm_bell"},
        {"wavefolder", "datit.wavefolder_osc"},
        {"west_coast", "datit.west_coast_fold"},
        {"supersaw", "datit.supersaw_core"},
        {"hard_sync", "datit.hard_sync_lead"},
        {"chaos", "datit.chaotic_attractor"},
        {"attractor", "datit.chaotic_attractor"},
        {"triode", "datit.tube_triode"},
        {"tube", "datit.tube_triode"},
        {"tape", "datit.tape_saturation"},
        {"ping_pong", "datit.ping_pong_echo"},
        {"echo", "datit.ping_pong_echo"},
        {"wobble", "datit.tape_wobble_dly"},
        {"diffusion", "datit.diffusion_tank"},
        {"barberpole", "datit.barberpole_phaser"},
        {"phaser", "datit.barberpole_phaser"},
        {"chorus", "datit.micro_chorus"},
        {"vinyl", "datit.lofi_vinyl"},
        {"lofi", "datit.lofi_vinyl"},
        {"compressor", "datit.soft_compressor"},
        {"bit", "datit.bit_quantize"},
        {"ring_mod", "datit.ring_mod_fx"},
        {"ring", "datit.ring_mod_fx"},
        {"sub_bass", "datit.sub_bass_shelf"},
        {"kick", "datit.kick_resonator"}
    };

    for (const auto& e : kDirectMap) {
        if (lc.find(e.kw) != std::string::npos && registry.find(e.typeId) != nullptr)
            return e.typeId;
    }

    // Fallback search across all 4 built-in Datit banks
    const auto checkBank = [&](std::span<const nodes::DatitModuleSpec> bank) -> std::string {
        for (const auto& sp : bank) {
            const std::string idLc = toLowerDatit(sp.typeId);
            const std::string nameLc = toLowerDatit(sp.displayName);
            if (lc.find(idLc) != std::string::npos || lc.find(nameLc) != std::string::npos)
                return sp.typeId;
        }
        return {};
    };
    if (auto r = checkBank(nodes::getDatitLibraryBank1()); !r.empty()) return r;
    if (auto r = checkBank(nodes::getDatitLibraryBank2()); !r.empty()) return r;
    if (auto r = checkBank(nodes::getDatitLibraryBank3()); !r.empty()) return r;
    if (auto r = checkBank(nodes::getDatitLibraryBank4()); !r.empty()) return r;
    return {};
}

bool isFxBuiltInDatit(std::string_view typeId, std::string_view lc)
{
    const bool explicitInst = lc.find("synth") != std::string::npos || lc.find("voice") != std::string::npos
        || lc.find("keys") != std::string::npos || lc.find("pad") != std::string::npos
        || lc.find("bass") != std::string::npos || lc.find("lead") != std::string::npos
        || lc.find("pluck") != std::string::npos || lc.find("bell") != std::string::npos
        || lc.find("instrument") != std::string::npos;
    if (explicitInst && lc.find("fx") == std::string::npos && lc.find("effect") == std::string::npos
        && lc.find("rack") == std::string::npos) {
        return false;
    }

    if (lc.find("fx") != std::string::npos || lc.find("effect") != std::string::npos ||
        lc.find("filter") != std::string::npos || lc.find("echo") != std::string::npos ||
        lc.find("reverb") != std::string::npos || lc.find("chorus") != std::string::npos ||
        lc.find("saturat") != std::string::npos || lc.find("compressor") != std::string::npos) {
        return true;
    }
    for (const auto& bank : {nodes::getDatitLibraryBank1(), nodes::getDatitLibraryBank2(),
                             nodes::getDatitLibraryBank3(), nodes::getDatitLibraryBank4()}) {
        for (const auto& sp : bank) {
            if (typeId == sp.typeId) {
                const std::string catLc = toLowerDatit(sp.category);
                return catLc != "datit synths";
            }
        }
    }
    return false;
}

} // namespace

void buildDatitDspPatch(
    PatchDocument& doc,
    const AssistParsedIntent& intent,
    const AssistExecutionOptions& options,
    const nodes::NodeRegistry& registry)
{
    const std::string lc = toLowerDatit(intent.rawPrompt);
    const std::string explicitKey = !intent.datitModuleTypeId.empty() ? intent.datitModuleTypeId : lc;
    const auto* prog73 = McpDocsIndex::findDatit73Program(explicitKey);

    std::string chosenTypeId = intent.datitModuleTypeId;
    if (chosenTypeId.empty() && !intent.datitCustomVm && prog73 == nullptr)
        chosenTypeId = resolveBuiltInDatitModule(lc, registry);

    const bool useCustomVm = intent.datitCustomVm
        || (prog73 != nullptr && (chosenTypeId.empty() || registry.find(chosenTypeId) == nullptr))
        || lc.find("datit.vm") != std::string::npos
        || lc.find("custom datit") != std::string::npos
        || lc.find("custom dsp") != std::string::npos
        || chosenTypeId.empty()
        || registry.find(chosenTypeId) == nullptr;

    const std::string actualNodeType = useCustomVm ? std::string("datit.vm") : chosenTypeId;
    const bool fxRole = intent.datitIsFx || (prog73 && useCustomVm ? prog73->isFx : isFxBuiltInDatit(actualNodeType, lc));
    const bool autonomousGen = useCustomVm && (prog73 != nullptr) && !fxRole && !prog73->isInstrument;
    const bool directVmInst = useCustomVm && (prog73 != nullptr) && !fxRole && prog73->isInstrument;

    doc.clear(false);
    doc.meta().pluginRole = fxRole ? "Effect" : "Instrument";

    const uint32_t accCol = intent.hasRequestedColors ? intent.requestedAccentArgb
        : ((options.applyStyle && options.activeStyle.styleFileFound) ? options.activeStyle.lightColor : 0xff10b981u);
    const uint32_t bgCol = intent.hasRequestedColors ? intent.requestedPanelBgArgb
        : ((options.applyStyle && options.activeStyle.styleFileFound) ? options.activeStyle.backgroundColor : 0xff0b1218u);
    const uint32_t plateCol = (options.applyStyle && options.activeStyle.styleFileFound)
        ? options.activeStyle.platesColor : 0xff14202au;
    const uint32_t txtCol = (options.applyStyle && options.activeStyle.styleFileFound)
        ? options.activeStyle.textColor : 0xffe6edf3u;

    uint64_t entryOutNodeId = 0;
    uint64_t polyId = 0;
    uint64_t lfoId = doc.addNode(registry, "mod.lfo", 260.0f, 300.0f, false);
    doc.setNodeParam(lfoId, "rateHz", 0.42f, false);
    doc.setNodeParam(lfoId, "depth", 0.35f, false);

    if (fxRole) {
        entryOutNodeId = doc.addNode(registry, "core.audio_in", 60.0f, 120.0f, false);
    } else if (autonomousGen || directVmInst) {
        if (directVmInst) {
            const uint64_t midiId = doc.addNode(registry, "core.midi_in", 40.0f, 120.0f, false);
            const uint64_t m2cvId = doc.addNode(registry, "midi.note_to_cv", 220.0f, 120.0f, false);
            const uint64_t envId = doc.addNode(registry, "mod.adsr", 220.0f, 240.0f, false);
            doc.setNodeParam(envId, "attack", 0.008f, false);
            doc.setNodeParam(envId, "decay", 0.25f, false);
            doc.setNodeParam(envId, "sustain", 0.68f, false);
            doc.setNodeParam(envId, "release", 0.28f, false);
            connectNodes(doc, registry, midiId, "midiOut", core::SignalType::Midi, m2cvId, "midiIn");
            connectNodes(doc, registry, m2cvId, "gateCv", core::SignalType::CV, envId, "gateCv");
            polyId = m2cvId;
            entryOutNodeId = envId;
        }
    } else {
        const uint64_t midiId = doc.addNode(registry, "core.midi_in", 40.0f, 120.0f, false);
        polyId = doc.addNode(registry, "mod.poly_module", 250.0f, 120.0f, false);
        doc.setNodeParam(polyId, "voices", static_cast<float>(std::clamp(intent.voices, 1u, 16u)), false);
        if (auto* pn = doc.findNode(polyId)) {
            pn->label = "Datit Voice Core";
            if (!pn->subgraph)
                pn->subgraph = std::make_unique<PatchDocument>();
            pn->subgraph->clear(false);
            auto& sub = *pn->subgraph;
            const uint64_t vi = sub.addNode(registry, "poly.voice_info", 40.0f, 90.0f, false);
            const uint64_t osc = sub.addNode(registry, "osc.basic", 230.0f, 70.0f, false);
            sub.setNodeParam(osc, "waveform", 2.0f, false); // Saw harmonic core
            const uint64_t adsr = sub.addNode(registry, "mod.adsr", 230.0f, 210.0f, false);
            sub.setNodeParam(adsr, "attack", 0.008f, false);
            sub.setNodeParam(adsr, "decay", 0.28f, false);
            sub.setNodeParam(adsr, "sustain", 0.65f, false);
            sub.setNodeParam(adsr, "release", 0.32f, false);
            const uint64_t vca = sub.addNode(registry, "util.gain", 440.0f, 90.0f, false);
            sub.setNodeParam(vca, "gain", 0.0f, false); // Zero baseline gain so ADSR modCv closes cleanly!
            const uint64_t pOut = sub.addNode(registry, "poly.audio_out", 630.0f, 90.0f, false);

            connectNodes(sub, registry, vi, "pitchCv", core::SignalType::CV, osc, "pitchCv");
            connectNodes(sub, registry, vi, "gateCv", core::SignalType::CV, adsr, "gateCv");
            connectNodes(sub, registry, osc, "out", core::SignalType::Audio, vca, "in");
            connectNodes(sub, registry, adsr, "envOut", core::SignalType::CV, vca, "modCv");
            connectAudioPair(sub, registry, vca, pOut);
        }
        connectNodes(doc, registry, midiId, "midiOut", core::SignalType::Midi, polyId, "midiIn");
        if (intent.autoPlayClock && registry.find("seq.master_clock") != nullptr && registry.find("seq.step_seq16") != nullptr) {
            const uint64_t clkId = doc.addNode(registry, "seq.master_clock", 40.0f, 250.0f, false);
            doc.setNodeParam(clkId, "bpmOrRatio", 114.0f, false);
            const uint64_t seqId = doc.addNode(registry, "seq.step_seq16", 190.0f, 250.0f, false);
            doc.setNodeParam(seqId, "steps", 16.0f, false);
            connectNodes(doc, registry, clkId, "trigOut", core::SignalType::CV, seqId, "clockIn");
            connectNodes(doc, registry, seqId, "midiOut", core::SignalType::Midi, polyId, "midiIn");
        }
        entryOutNodeId = polyId;
    }

    const uint64_t datitId = doc.addNode(registry, actualNodeType, 500.0f, 120.0f, false);
    const DatitVmProgramRecipe* vmRecipe = nullptr;
    DatitVmProgramRecipe vmRecipeCopy;
    if (useCustomVm) {
        if (prog73 != nullptr && lc.find("onepole") == std::string::npos) {
            vmRecipeCopy.id = prog73->id;
            vmRecipeCopy.title = "Datit: " + prog73->name;
            vmRecipeCopy.source = prog73->source;
            for (const auto& lbl : prog73->paramLabels)
                vmRecipeCopy.knobLabelsAndDefaults.push_back({lbl, 0.5f});
        } else {
            vmRecipeCopy = selectCustomVmRecipe(lc);
        }
        vmRecipe = &vmRecipeCopy;
    }
    std::string finalTitle = (useCustomVm && vmRecipe != nullptr) ? vmRecipe->title : actualNodeType;
    if (!useCustomVm) {
        if (const auto* meta = registry.find(actualNodeType))
            finalTitle = std::string("Datit: ") + meta->displayName;
    }
    doc.meta().name = finalTitle;

    if (auto* dn = doc.findNode(datitId)) {
        dn->label = finalTitle;
        if (useCustomVm && vmRecipe != nullptr) {
            const auto fe = core::datit::DatitCompilerFrontend::compileSource(vmRecipe->source);
            if (fe.success) {
                dn->state["source"] = vmRecipe->source;
                if (dn->processor) {
                    dn->processor->setProgramSource(vmRecipe->source);
                    const auto params = dn->processor->getParameters();
                    for (size_t i = 0; i < params.size() && i < vmRecipeCopy.knobLabelsAndDefaults.size(); ++i) {
                        vmRecipeCopy.knobLabelsAndDefaults[i].second = params[i].defaultValue;
                        doc.setNodeParam(datitId, "p" + std::to_string(i), params[i].defaultValue, false);
                    }
                } else {
                    for (size_t i = 0; i < vmRecipeCopy.knobLabelsAndDefaults.size(); ++i)
                        doc.setNodeParam(datitId, "p" + std::to_string(i), vmRecipeCopy.knobLabelsAndDefaults[i].second, false);
                }
            }
        }
    }

    if (directVmInst) {
        connectNodes(doc, registry, entryOutNodeId, "envOut", core::SignalType::CV, datitId, "cv1");
        connectNodes(doc, registry, polyId, "pitchCv", core::SignalType::CV, datitId, "cv2");
    } else if (!autonomousGen && entryOutNodeId != 0) {
        connectAudioPair(doc, registry, entryOutNodeId, datitId);
        connectNodes(doc, registry, lfoId, "", core::SignalType::CV, datitId, "cv1");
    } else {
        connectNodes(doc, registry, lfoId, "", core::SignalType::CV, datitId, "cv1");
    }

    const uint64_t revId = doc.addNode(registry, "fx.fdn_reverb", 720.0f, 120.0f, false);
    doc.setNodeParam(revId, "mix", fxRole ? 0.16f : 0.24f, false);
    doc.setNodeParam(revId, "size", 0.62f, false);
    connectAudioPair(doc, registry, datitId, revId);

    const uint64_t tapId = doc.addNode(registry, "util.scope_tap", 910.0f, 120.0f, false);
    connectAudioPair(doc, registry, revId, tapId);

    const uint64_t limId = doc.addNode(registry, "sys.safety_limiter", 1070.0f, 120.0f, false);
    doc.setNodeParam(limId, "level", 0.96f, false);
    connectAudioPair(doc, registry, tapId, limId);

    const uint64_t outId = doc.addNode(registry, "core.audio_out", 1240.0f, 120.0f, false);
    doc.setNodeParam(outId, "gain", 0.80f, false);
    connectAudioPair(doc, registry, limId, outId);

    // Build clean non-overlapping Front Panel (480 x 280) with exposed DAW knobs
    auto& sc = doc.scene();
    sc.width = 480.0f;
    sc.height = 280.0f;
    sc.backgroundColor = bgCol;
    sc.accentColor = accCol;
    sc.panelTitle = finalTitle;
    sc.panelLocked = true;
    if (options.applyStyle && (options.activeStyle.styleFileFound || options.activeStyle.referenceAnalysis.valid)) {
        sc.fontName = options.activeStyle.fontName.empty() ? "Inter" : options.activeStyle.fontName;
        sc.lookMode = options.activeStyle.lookMode;
        sc.knobStyle = options.activeStyle.knobStyle;
        sc.meterStyle = options.activeStyle.meterStyle;
        sc.knobsColor = options.activeStyle.knobsColor;
        sc.hasWoodCheeks = options.activeStyle.hasWoodCheeks;
        sc.noSectionBadges = options.activeStyle.noSectionBadges;
        sc.singleAccentOnly = options.activeStyle.singleAccentOnly;
        sc.uppercaseLabels = options.activeStyle.uppercaseLabels;
    }

    SceneWidgetModel plate;
    plate.id = doc.allocateId();
    plate.kind = SceneWidgetKind::Shape;
    plate.cornerRadius = 10.0f;
    plate.label = useCustomVm ? "DATIT VM BYTECODE DSP" : "DATIT LIBRARY DSP";
    plate.x = 16.0f;
    plate.y = 50.0f;
    plate.w = 448.0f;
    plate.h = 214.0f;
    plate.bgColor = plateCol;
    plate.accentColor = accCol;
    plate.textColor = txtCol;
    plate.binding.dawSlotIndex = -1;
    doc.addSceneWidget(std::move(plate), false);

    SceneWidgetModel hdr;
    hdr.id = doc.allocateId();
    hdr.kind = SceneWidgetKind::Label;
    hdr.label = finalTitle;
    hdr.x = 16.0f;
    hdr.y = 12.0f;
    hdr.w = 320.0f;
    hdr.h = 28.0f;
    hdr.fontSize = 15.0f;
    hdr.accentColor = accCol;
    hdr.bgColor = bgCol;
    hdr.textColor = txtCol;
    hdr.binding.dawSlotIndex = -1;
    doc.addSceneWidget(std::move(hdr), false);

    SceneWidgetModel scope;
    scope.id = doc.allocateId();
    scope.kind = SceneWidgetKind::ScopeDisplay;
    scope.label = "Datit Scope";
    scope.x = 28.0f;
    scope.y = 66.0f;
    scope.w = 188.0f;
    scope.h = 92.0f;
    scope.scopeNodeId = tapId;
    scope.accentColor = accCol;
    scope.bgColor = bgCol;
    scope.textColor = txtCol;
    scope.binding.dawSlotIndex = -1;
    doc.addSceneWidget(std::move(scope), false);

    int32_t slot = 0;
    if (useCustomVm && vmRecipe != nullptr) {
        float kx = 228.0f;
        for (size_t i = 0; i < vmRecipe->knobLabelsAndDefaults.size() && i < 3; ++i) {
            const auto& kd = vmRecipe->knobLabelsAndDefaults[i];
            doc.addSceneWidget(makePanelKnob(doc.allocateId(), kd.first, kx, 66.0f, accCol, plateCol, txtCol,
                                             datitId, registry, "datit.vm", "p" + std::to_string(i),
                                             kd.second, slot++, 74.0f, 88.0f), false);
            kx += 78.0f;
        }
        doc.addSceneWidget(makePanelKnob(doc.allocateId(), "Mix", 28.0f, 168.0f, accCol, plateCol, txtCol,
                                         datitId, registry, "datit.vm", "mix", 1.0f, slot++, 80.0f, 88.0f), false);
    } else if (const auto* meta = registry.find(actualNodeType)) {
        const auto& params = meta->parameters;
        float kx = 228.0f;
        float ky = 66.0f;
        for (size_t i = 0; i < params.size() && slot < 4; ++i) {
            doc.addSceneWidget(makePanelKnob(doc.allocateId(), params[i].displayName, kx, ky, accCol, plateCol, txtCol,
                                             datitId, registry, actualNodeType, params[i].id,
                                             params[i].defaultValue, slot++, 74.0f, 88.0f), false);
            kx += 78.0f;
            if (kx > 390.0f) { kx = 28.0f; ky = 168.0f; }
        }
    }

    doc.addSceneWidget(makePanelKnob(doc.allocateId(), "Space", 114.0f, 168.0f, accCol, plateCol, txtCol,
                                     revId, registry, "fx.fdn_reverb", "mix", fxRole ? 0.16f : 0.24f, slot++, 80.0f, 88.0f), false);
    doc.addSceneWidget(makePanelKnob(doc.allocateId(), "LFO Depth", 200.0f, 168.0f, accCol, plateCol, txtCol,
                                     lfoId, registry, "mod.lfo", "depth", 0.35f, slot++, 80.0f, 88.0f), false);
    doc.addSceneWidget(makePanelKnob(doc.allocateId(), "Master", 286.0f, 168.0f, accCol, plateCol, txtCol,
                                     outId, registry, "core.audio_out", "gain", 0.80f, slot++, 80.0f, 88.0f), false);
}

} // namespace plugit::model::detail
