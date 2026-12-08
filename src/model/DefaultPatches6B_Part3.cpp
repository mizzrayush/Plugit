#include "plugit/model/PatchDocument.h"
#include "plugit/model/ShowcasePanelBuilder.h"
#include <algorithm>

namespace plugit::model::detail {
namespace {

SceneWidgetModel makeKnob6B3(uint64_t wid, std::string label, float x, float y, uint32_t accent,
                             uint64_t nodeId, std::string paramName, std::string exposedId,
                             int32_t slot, float minV, float maxV, float defV, float skew, std::string unit)
{
    SceneWidgetModel w;
    w.id = wid;
    w.kind = SceneWidgetKind::RotaryKnob;
    w.label = std::move(label);
    w.x = x;
    w.y = y;
    w.w = 96.0f;
    w.h = 112.0f;
    w.accentColor = accent;
    w.binding = {wid, nodeId, std::move(paramName), std::move(exposedId), w.label, slot, minV, maxV, defV, skew, std::move(unit)};
    return w;
}

void addPanelChrome6B3(PatchDocument& doc, std::string title, uint32_t accent, bool includeKeyboard)
{
    ShowcasePanelBuilder::polishLegacyChrome(doc, 0, title, accent, includeKeyboard, false);
}

} // namespace

bool loadShowcasePart3(PatchDocument& doc, const std::string& id, const nodes::NodeRegistry& reg)
{
    if (id == "karplus_acoustic_harp") {
        doc.meta() = {"fac6b_harp", "Karplus Acoustic Harp", "Plugit 6B Pro", "Pluck", "instrument"};
        doc.exportConfig().pluginName = "KarplusAcousticHarp";
        doc.exportConfig().pluginCode = "Khp6";
        doc.exportConfig().isSynth = true;
        doc.exportConfig().needsMidiInput = true;

        const uint64_t midiId = doc.addNode(reg, "core.midi_in", 40.0f, 160.0f, false);
        const uint64_t cvId = doc.addNode(reg, "midi.note_to_cv", 220.0f, 160.0f, false);
        const uint64_t harpId = doc.addNode(reg, "inst.karplus_pro", 430.0f, 160.0f, false);
        const uint64_t eqId = doc.addNode(reg, "flt.parametric_eq4", 650.0f, 160.0f, false);
        const uint64_t plateId = doc.addNode(reg, "fx.plate_reverb", 870.0f, 160.0f, false);
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 1090.0f, 160.0f, false);

        doc.setNodeParam(harpId, "damp", 0.24f, false);
        doc.setNodeParam(harpId, "decay", 0.9968f, false);
        doc.setNodeParam(harpId, "pickPos", 0.19f, false);
        doc.setNodeParam(harpId, "sympathetic", 0.34f, false);
        doc.setNodeParam(plateId, "size", 0.78f, false);
        doc.setNodeParam(plateId, "decay", 0.84f, false);
        doc.setNodeParam(plateId, "mix", 0.28f, false);

        doc.addCable(core::SignalType::Midi, midiId, 0, cvId, 0, false);
        doc.addCable(core::SignalType::CV, cvId, 0, harpId, 0, false);
        doc.addCable(core::SignalType::CV, cvId, 2, harpId, 1, false);
        doc.addCable(core::SignalType::Audio, harpId, 0, eqId, 0, false);
        doc.addCable(core::SignalType::Audio, harpId, 0, eqId, 1, false);
        doc.addCable(core::SignalType::Audio, eqId, 0, plateId, 0, false);
        doc.addCable(core::SignalType::Audio, eqId, 1, plateId, 1, false);
        doc.addCable(core::SignalType::Audio, plateId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, plateId, 1, outId, 1, false);

        constexpr uint32_t kAcc = 0xff38bdf8u;
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Bridge Damp", 36, 70, kAcc, harpId, "damp", "damp", 0, 0.05f, 0.94f, 0.24f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "String Decay", 148, 70, kAcc, harpId, "decay", "decay", 1, 0.90f, 0.9996f, 0.9968f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Pick Position", 260, 70, kAcc, harpId, "pickPos", "pick", 2, 0.05f, 0.50f, 0.19f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Sympathetic", 372, 70, kAcc, harpId, "sympathetic", "symp", 3, 0.0f, 0.6f, 0.34f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Plate Mix", 484, 70, kAcc, plateId, "mix", "plateMix", 4, 0.0f, 1.0f, 0.28f, 1.0f, ""), false);
        addPanelChrome6B3(doc, "KARPLUS ACOUSTIC HARP — Thiran Waveguide + Sympathetic Plate", kAcc, true);
        return true;
    }

    if (id == "dx4_fm_bell_chorus") {
        doc.meta() = {"fac6b_dx4bell", "DX4 FM Bell Chorus", "Plugit 6B Pro", "FM Synth", "instrument"};
        doc.exportConfig().pluginName = "Dx4FmBellChorus";
        doc.exportConfig().pluginCode = "Dx4b";
        doc.exportConfig().isSynth = true;
        doc.exportConfig().needsMidiInput = true;

        const uint64_t midiId = doc.addNode(reg, "core.midi_in", 40.0f, 160.0f, false);
        const uint64_t cvId = doc.addNode(reg, "midi.note_to_cv", 220.0f, 160.0f, false);
        const uint64_t fmId = doc.addNode(reg, "inst.fm4_dx", 430.0f, 160.0f, false);
        const uint64_t chId = doc.addNode(reg, "fx.chorus", 650.0f, 160.0f, false);
        const uint64_t fdnId = doc.addNode(reg, "fx.fdn_reverb", 870.0f, 160.0f, false);
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 1090.0f, 160.0f, false);

        doc.setNodeParam(fmId, "algo", 2.0f, false);
        doc.setNodeParam(fmId, "index", 4.2f, false);
        doc.setNodeParam(fmId, "feedback", 0.48f, false);
        doc.setNodeParam(fmId, "ratio2", 3.5f, false);
        doc.setNodeParam(fmId, "ratio3", 7.0f, false);
        doc.setNodeParam(fmId, "decayMs", 950.0f, false);
        doc.setNodeParam(fdnId, "mix", 0.36f, false);

        doc.addCable(core::SignalType::Midi, midiId, 0, cvId, 0, false);
        doc.addCable(core::SignalType::CV, cvId, 0, fmId, 0, false);
        doc.addCable(core::SignalType::CV, cvId, 2, fmId, 1, false);
        doc.addCable(core::SignalType::Audio, fmId, 0, chId, 0, false);
        doc.addCable(core::SignalType::Audio, fmId, 1, chId, 1, false);
        doc.addCable(core::SignalType::Audio, chId, 0, fdnId, 0, false);
        doc.addCable(core::SignalType::Audio, chId, 1, fdnId, 1, false);
        doc.addCable(core::SignalType::Audio, fdnId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, fdnId, 1, outId, 1, false);

        constexpr uint32_t kAcc = 0xffa78bfau;
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "DX Algorithm", 36, 70, kAcc, fmId, "algo", "algo", 0, 0.0f, 7.0f, 2.0f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "FM Index", 148, 70, kAcc, fmId, "index", "index", 1, 0.0f, 12.0f, 4.2f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Op4 Feedback", 260, 70, kAcc, fmId, "feedback", "fb", 2, 0.0f, 1.8f, 0.48f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Mod Decay", 372, 70, kAcc, fmId, "decayMs", "decMs", 3, 20.0f, 2000.0f, 950.0f, 0.5f, "ms"), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Hall Mix", 484, 70, kAcc, fdnId, "mix", "revMix", 4, 0.0f, 1.0f, 0.36f, 1.0f, ""), false);
        addPanelChrome6B3(doc, "DX4 FM BELL CHORUS — 8-Algo 4-Op FM + Stereo Chorus + FDN", kAcc, true);
        return true;
    }

    if (id == "modal_marimba_fdn") {
        doc.meta() = {"fac6b_marimba", "Modal Marimba FDN", "Plugit 6B Pro", "Physical", "instrument"};
        doc.exportConfig().pluginName = "ModalMarimbaFdn";
        doc.exportConfig().pluginCode = "Mmb6";
        doc.exportConfig().isSynth = true;
        doc.exportConfig().needsMidiInput = true;

        const uint64_t midiId = doc.addNode(reg, "core.midi_in", 40.0f, 160.0f, false);
        const uint64_t cvId = doc.addNode(reg, "midi.note_to_cv", 220.0f, 160.0f, false);
        const uint64_t modId = doc.addNode(reg, "inst.modal_perc", 430.0f, 160.0f, false);
        const uint64_t fdnId = doc.addNode(reg, "fx.fdn_reverb", 660.0f, 160.0f, false);
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 890.0f, 160.0f, false);

        doc.setNodeParam(modId, "geometry", 0.0f, false);
        doc.setNodeParam(modId, "decay", 1.15f, false);
        doc.setNodeParam(modId, "ratio", 0.92f, false);
        doc.setNodeParam(modId, "strikePos", 0.26f, false);
        doc.setNodeParam(modId, "hardness", 0.74f, false);
        doc.setNodeParam(fdnId, "size", 0.65f, false);
        doc.setNodeParam(fdnId, "mix", 0.30f, false);

        doc.addCable(core::SignalType::Midi, midiId, 0, cvId, 0, false);
        doc.addCable(core::SignalType::CV, cvId, 0, modId, 0, false);
        doc.addCable(core::SignalType::CV, cvId, 2, modId, 1, false);
        doc.addCable(core::SignalType::Audio, modId, 0, fdnId, 0, false);
        doc.addCable(core::SignalType::Audio, modId, 0, fdnId, 1, false);
        doc.addCable(core::SignalType::Audio, fdnId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, fdnId, 1, outId, 1, false);

        constexpr uint32_t kAcc = 0xfffbbf24u;
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Body Type", 36, 70, kAcc, modId, "geometry", "geom", 0, 0.0f, 3.0f, 0.0f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Ring Time", 148, 70, kAcc, modId, "decay", "ring", 1, 0.05f, 4.0f, 1.15f, 1.0f, "s"), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Inharmonicity", 260, 70, kAcc, modId, "ratio", "inharm", 2, 0.0f, 1.5f, 0.92f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Mallet Hard", 372, 70, kAcc, modId, "hardness", "hard", 3, 0.05f, 1.0f, 0.74f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Room Mix", 484, 70, kAcc, fdnId, "mix", "mix", 4, 0.0f, 1.0f, 0.30f, 1.0f, ""), false);
        addPanelChrome6B3(doc, "MODAL MARIMBA FDN — 12-Mode Coupled Bar Resonator + Hadamard Hall", kAcc, true);
        return true;
    }

    if (id == "hilbert_barberpole_fx") {
        doc.meta() = {"fac6b_barberpole", "Hilbert Barberpole FX", "Plugit 6B Pro", "Effect", "fx"};
        doc.exportConfig().pluginName = "HilbertBarberpoleFx";
        doc.exportConfig().pluginCode = "Hbp6";
        doc.exportConfig().isSynth = false;
        doc.exportConfig().needsMidiInput = false;

        const uint64_t inId = doc.addNode(reg, "core.audio_in", 40.0f, 160.0f, false);
        const uint64_t shfId = doc.addNode(reg, "fx.freq_shifter", 260.0f, 160.0f, false);
        const uint64_t phsId = doc.addNode(reg, "fx.phaser_allpass", 490.0f, 160.0f, false);
        const uint64_t shId = doc.addNode(reg, "fx.shimmer_fdn", 720.0f, 160.0f, false);
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 950.0f, 160.0f, false);

        doc.setNodeParam(shfId, "shiftHz", 14.5f, false);
        doc.setNodeParam(shfId, "feedback", 0.20f, false);
        doc.setNodeParam(shfId, "mix", 0.65f, false);
        doc.setNodeParam(phsId, "rateHz", 0.42f, false);
        doc.setNodeParam(phsId, "feedback", 0.38f, false);
        doc.setNodeParam(shId, "decay", 0.64f, false);
        doc.setNodeParam(shId, "mix", 0.26f, false);

        doc.addCable(core::SignalType::Audio, inId, 0, shfId, 0, false);
        doc.addCable(core::SignalType::Audio, inId, 1, shfId, 1, false);
        doc.addCable(core::SignalType::Audio, shfId, 0, phsId, 0, false);
        doc.addCable(core::SignalType::Audio, shfId, 1, phsId, 1, false);
        doc.addCable(core::SignalType::Audio, phsId, 0, shId, 0, false);
        doc.addCable(core::SignalType::Audio, phsId, 1, shId, 1, false);
        doc.addCable(core::SignalType::Audio, shId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, shId, 1, outId, 1, false);

        constexpr uint32_t kAcc = 0xff2dd4bfu;
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Shift Hz", 36, 70, kAcc, shfId, "shiftHz", "shiftHz", 0, -1200.0f, 1200.0f, 14.5f, 1.0f, "Hz"), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Barberpole FB", 148, 70, kAcc, shfId, "feedback", "fb", 1, -0.85f, 0.85f, 0.20f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Phaser Rate", 260, 70, kAcc, phsId, "rateHz", "phsRate", 2, 0.05f, 8.0f, 0.42f, 0.5f, "Hz"), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Phaser FB", 372, 70, kAcc, phsId, "feedback", "phsFb", 3, -0.85f, 0.85f, 0.38f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Shimmer Mix", 484, 70, kAcc, shId, "mix", "shimMix", 4, 0.0f, 1.0f, 0.26f, 1.0f, ""), false);
        addPanelChrome6B3(doc, "HILBERT BARBERPOLE FX — SSB Analytic Shift + 8-Stage Phaser + Shimmer", kAcc, false);
        return true;
    }

    if (id == "turing_poly_markov") {
        doc.meta() = {"fac6b_markov", "Turing Poly Markov", "Plugit 6B Pro", "Generative", "instrument"};
        doc.exportConfig().pluginName = "TuringPolyMarkov";
        doc.exportConfig().pluginCode = "Tpm6";
        doc.exportConfig().isSynth = true;
        doc.exportConfig().needsMidiInput = true;

        const uint64_t midiId = doc.addNode(reg, "core.midi_in", 40.0f, 40.0f, false);
        const uint64_t clkId = doc.addNode(reg, "seq.swing_clock", 40.0f, 160.0f, false);
        const uint64_t mkvId = doc.addNode(reg, "midi.markov_melody", 220.0f, 160.0f, false);
        const uint64_t polyId = doc.addNode(reg, "mod.poly_module", 430.0f, 140.0f, false);
        const uint64_t dlyId = doc.addNode(reg, "fx.bbd_delay", 660.0f, 140.0f, false);
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 890.0f, 140.0f, false);

        doc.setNodeParam(mkvId, "probOrRule", 0.35f, false);
        doc.setNodeParam(mkvId, "rootNote", 57.0f, false);
        doc.setNodeParam(mkvId, "scale", 2.0f, false);
        doc.setNodeParam(polyId, "voices", 12.0f, false);
        doc.setNodeParam(polyId, "oversample", 1.0f, false);

        doc.addCable(core::SignalType::Midi, midiId, 0, mkvId, 0, false);
        doc.addCable(core::SignalType::Midi, midiId, 0, polyId, 0, false);
        doc.addCable(core::SignalType::CV, clkId, 0, mkvId, 1, false);
        doc.addCable(core::SignalType::Midi, mkvId, 0, polyId, 0, false);
        doc.addCable(core::SignalType::Audio, polyId, 0, dlyId, 0, false);
        doc.addCable(core::SignalType::Audio, polyId, 1, dlyId, 1, false);
        doc.addCable(core::SignalType::Audio, dlyId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, dlyId, 1, outId, 1, false);

        constexpr uint32_t kAcc = 0xff4ade80u;
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Markov Entropy", 36, 70, kAcc, mkvId, "probOrRule", "entropy", 0, 0.0f, 1.0f, 0.35f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Scale Mode", 148, 70, kAcc, mkvId, "scale", "scale", 1, 0.0f, 11.0f, 2.0f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Poly Voices", 260, 70, kAcc, polyId, "voices", "voices", 2, 1.0f, 32.0f, 12.0f, 1.0f, ""), false);
        addPanelChrome6B3(doc, "TURING POLY MARKOV — Generative Scale Matrix + 12v Poly + BBD", kAcc, true);
        return true;
    }

    if (id == "ms20_diode_acid303") {
        doc.meta() = {"fac6b_ms20acid", "MS-20 & 303 Acid Duo", "Plugit 6B Pro", "Bass", "instrument"};
        doc.exportConfig().pluginName = "Ms20DiodeAcid303";
        doc.exportConfig().pluginCode = "Ms36";
        doc.exportConfig().isSynth = true;
        doc.exportConfig().needsMidiInput = true;

        const uint64_t midiId = doc.addNode(reg, "core.midi_in", 40.0f, 160.0f, false);
        const uint64_t cvId = doc.addNode(reg, "midi.note_to_cv", 220.0f, 160.0f, false);
        const uint64_t oscId = doc.addNode(reg, "osc.basic", 410.0f, 160.0f, false);
        const uint64_t envId = doc.addNode(reg, "mod.adsr", 410.0f, 280.0f, false);
        const uint64_t msId = doc.addNode(reg, "flt.korg35_ms20", 600.0f, 160.0f, false);
        const uint64_t dioId = doc.addNode(reg, "flt.diode_ladder", 800.0f, 160.0f, false);
        const uint64_t vcaId = doc.addNode(reg, "util.gain", 930.0f, 160.0f, false);
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 1080.0f, 160.0f, false);

        doc.setNodeParam(oscId, "waveform", 2.0f, false);
        doc.setNodeParam(msId, "cutoffHz", 980.0f, false);
        doc.setNodeParam(msId, "resonance", 0.72f, false);
        doc.setNodeParam(msId, "drive", 3.4f, false);
        doc.setNodeParam(dioId, "cutoffHz", 1650.0f, false);
        doc.setNodeParam(dioId, "resonance", 0.65f, false);
        doc.setNodeParam(vcaId, "gain", 0.0f, false);

        doc.addCable(core::SignalType::Midi, midiId, 0, cvId, 0, false);
        doc.addCable(core::SignalType::CV, cvId, 0, oscId, 0, false);
        doc.addCable(core::SignalType::CV, cvId, 2, envId, 0, false);
        doc.addCable(core::SignalType::Audio, oscId, 0, msId, 0, false);
        doc.addCable(core::SignalType::Audio, msId, 0, dioId, 0, false);
        doc.addCable(core::SignalType::Audio, dioId, 0, vcaId, 0, false);
        doc.addCable(core::SignalType::CV, envId, 0, vcaId, 1, false);
        doc.addCable(core::SignalType::Audio, vcaId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, vcaId, 0, outId, 1, false);

        constexpr uint32_t kAcc = 0xfffb7185u;
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "MS-20 Cutoff", 36, 70, kAcc, msId, "cutoffHz", "msCut", 0, 20.0f, 18000.0f, 980.0f, 0.35f, "Hz"), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "MS-20 Peak", 148, 70, kAcc, msId, "resonance", "msRes", 1, 0.0f, 1.0f, 0.72f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Sallen Drive", 260, 70, kAcc, msId, "drive", "msDrive", 2, 0.5f, 8.0f, 3.4f, 1.0f, "x"), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "303 Cutoff", 372, 70, kAcc, dioId, "cutoffHz", "dioCut", 3, 20.0f, 18000.0f, 1650.0f, 0.35f, "Hz"), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "303 Squelch", 484, 70, kAcc, dioId, "resonance", "dioRes", 4, 0.0f, 1.0f, 0.65f, 1.0f, ""), false);
        addPanelChrome6B3(doc, "MS-20 & 303 ACID DUO — Cascaded Korg-35 + Diode Ladder", kAcc, true);
        return true;
    }

    if (id == "drawbar_organ_rotary") {
        doc.meta() = {"fac6b_organ", "Drawbar Organ Rotary", "Plugit 6B Pro", "Keys", "instrument"};
        doc.exportConfig().pluginName = "DrawbarOrganRotary";
        doc.exportConfig().pluginCode = "Org6";
        doc.exportConfig().isSynth = true;
        doc.exportConfig().needsMidiInput = true;

        const uint64_t midiId = doc.addNode(reg, "core.midi_in", 40.0f, 160.0f, false);
        const uint64_t cvId = doc.addNode(reg, "midi.note_to_cv", 220.0f, 160.0f, false);
        const uint64_t orgId = doc.addNode(reg, "inst.organ_drawbar", 420.0f, 160.0f, false);
        const uint64_t rotId = doc.addNode(reg, "fx.rotary_speaker", 640.0f, 160.0f, false);
        const uint64_t fdnId = doc.addNode(reg, "fx.fdn_reverb", 860.0f, 160.0f, false);
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 1080.0f, 160.0f, false);

        doc.setNodeParam(orgId, "draw16", 0.85f, false);
        doc.setNodeParam(orgId, "draw8", 0.92f, false);
        doc.setNodeParam(orgId, "draw4", 0.68f, false);
        doc.setNodeParam(orgId, "percussion", 0.55f, false);
        doc.setNodeParam(rotId, "speed", 0.78f, false);
        doc.setNodeParam(fdnId, "mix", 0.22f, false);

        doc.addCable(core::SignalType::Midi, midiId, 0, cvId, 0, false);
        doc.addCable(core::SignalType::CV, cvId, 0, orgId, 0, false);
        doc.addCable(core::SignalType::CV, cvId, 2, orgId, 1, false);
        doc.addCable(core::SignalType::Audio, orgId, 0, rotId, 0, false);
        doc.addCable(core::SignalType::Audio, orgId, 1, rotId, 1, false);
        doc.addCable(core::SignalType::Audio, rotId, 0, fdnId, 0, false);
        doc.addCable(core::SignalType::Audio, rotId, 1, fdnId, 1, false);
        doc.addCable(core::SignalType::Audio, fdnId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, fdnId, 1, outId, 1, false);

        constexpr uint32_t kAcc = 0xfff59e0bu;
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "16' Sub", 36, 70, kAcc, orgId, "draw16", "d16", 0, 0.0f, 1.0f, 0.85f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "8' Principal", 148, 70, kAcc, orgId, "draw8", "d8", 1, 0.0f, 1.0f, 0.92f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Percussion", 260, 70, kAcc, orgId, "percussion", "perc", 2, 0.0f, 1.0f, 0.55f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Leslie Speed", 372, 70, kAcc, rotId, "speed", "rotSpd", 3, 0.0f, 1.0f, 0.78f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Doppler", 484, 70, kAcc, rotId, "doppler", "dop", 4, 0.0f, 1.0f, 0.65f, 1.0f, ""), false);
        addPanelChrome6B3(doc, "DRAWBAR ORGAN ROTARY — 9-Wheel B3 + Horn/Drum Leslie", kAcc, true);
        return true;
    }

    if (id == "solina_bbd_strings") {
        doc.meta() = {"fac6b_solina", "Solina BBD Strings", "Plugit 6B Pro", "Strings", "instrument"};
        doc.exportConfig().pluginName = "SolinaBbdStrings";
        doc.exportConfig().pluginCode = "Sol6";
        doc.exportConfig().isSynth = true;
        doc.exportConfig().needsMidiInput = true;

        const uint64_t midiId = doc.addNode(reg, "core.midi_in", 40.0f, 160.0f, false);
        const uint64_t cvId = doc.addNode(reg, "midi.note_to_cv", 220.0f, 160.0f, false);
        const uint64_t strId = doc.addNode(reg, "inst.string_ensemble", 430.0f, 160.0f, false);
        const uint64_t phsId = doc.addNode(reg, "fx.phaser_allpass", 650.0f, 160.0f, false);
        const uint64_t plateId = doc.addNode(reg, "fx.plate_reverb", 870.0f, 160.0f, false);
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 1090.0f, 160.0f, false);

        doc.setNodeParam(strId, "detune", 0.52f, false);
        doc.setNodeParam(strId, "attackMs", 240.0f, false);
        doc.setNodeParam(strId, "releaseMs", 680.0f, false);
        doc.setNodeParam(strId, "chorusDepth", 0.85f, false);
        doc.setNodeParam(phsId, "rateHz", 0.35f, false);
        doc.setNodeParam(phsId, "mix", 0.42f, false);
        doc.setNodeParam(plateId, "mix", 0.38f, false);

        doc.addCable(core::SignalType::Midi, midiId, 0, cvId, 0, false);
        doc.addCable(core::SignalType::CV, cvId, 0, strId, 0, false);
        doc.addCable(core::SignalType::CV, cvId, 2, strId, 1, false);
        doc.addCable(core::SignalType::Audio, strId, 0, phsId, 0, false);
        doc.addCable(core::SignalType::Audio, strId, 1, phsId, 1, false);
        doc.addCable(core::SignalType::Audio, phsId, 0, plateId, 0, false);
        doc.addCable(core::SignalType::Audio, phsId, 1, plateId, 1, false);
        doc.addCable(core::SignalType::Audio, plateId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, plateId, 1, outId, 1, false);

        constexpr uint32_t kAcc = 0xff60a5fau;
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Ensemble", 36, 70, kAcc, strId, "detune", "det", 0, 0.0f, 1.0f, 0.52f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Bow Attack", 148, 70, kAcc, strId, "attackMs", "att", 1, 20.0f, 1200.0f, 240.0f, 0.5f, "ms"), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "BBD Chorus", 260, 70, kAcc, strId, "chorusDepth", "bbd", 2, 0.0f, 1.0f, 0.85f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Phaser Rate", 372, 70, kAcc, phsId, "rateHz", "phs", 3, 0.05f, 8.0f, 0.35f, 0.5f, "Hz"), false);
        doc.addSceneWidget(makeKnob6B3(doc.allocateId(), "Plate Mix", 484, 70, kAcc, plateId, "mix", "plate", 4, 0.0f, 1.0f, 0.38f, 1.0f, ""), false);
        addPanelChrome6B3(doc, "SOLINA BBD STRINGS — 6-Osc Ensemble + Triple BBD + 8-Stage Phaser", kAcc, true);
        return true;
    }

    return false;
}

} // namespace plugit::model::detail
