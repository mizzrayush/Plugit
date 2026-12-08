#include "plugit/model/PatchDocument.h"
#include "plugit/model/ShowcasePanelBuilder.h"
#include <algorithm>

namespace plugit::model::detail {
namespace {

SceneWidgetModel makeKnob6B2(uint64_t wid, std::string label, float x, float y, uint32_t accent,
                             uint64_t nodeId, std::string paramName, std::string exposedId,
                             int32_t slot, float minV, float maxV, float defV, float skew, std::string unit)
{
    SceneWidgetModel w;
    w.id = wid;
    w.kind = SceneWidgetKind::RotaryKnob;
    w.label = std::move(label);
    w.x = x; w.y = y; w.w = 96.0f; w.h = 112.0f;
    w.accentColor = accent;
    w.binding = {wid, nodeId, std::move(paramName), std::move(exposedId), w.label, slot, minV, maxV, defV, skew, std::move(unit)};
    return w;
}

void addPanelChrome6B2(PatchDocument& doc, std::string title, uint32_t accent, bool includeKeyboard)
{
    ShowcasePanelBuilder::polishLegacyChrome(doc, 0, title, accent, includeKeyboard, false);
}

} // namespace

bool loadShowcasePart2(PatchDocument& doc, const std::string& id, const nodes::NodeRegistry& reg)
{
    if (id == "groove_circle_drums") {
        doc.meta() = {"fac6b_groove_drums", "Groove Circle Analog Kit", "Plugit 6B Pro", "Drums", "instrument"};
        doc.exportConfig().pluginName = "GrooveCircleKit";
        doc.exportConfig().isSynth = true;
        doc.exportConfig().needsMidiInput = true;

        const uint64_t midiId = doc.addNode(reg, "core.midi_in", 60.0f, 40.0f, false);
        const uint64_t noteCv = doc.addNode(reg, "midi.note_to_cv", 240.0f, 40.0f, false);
        const uint64_t clkId = doc.addNode(reg, "seq.swing_clock", 60.0f, 160.0f, false);
        const uint64_t grvId = doc.addNode(reg, "comp.groove_circle", 240.0f, 120.0f, false);
        const uint64_t snrDiv = doc.addNode(reg, "seq.clock_divider_pro", 240.0f, 240.0f, false);
        const uint64_t hatDiv = doc.addNode(reg, "seq.clock_divider_pro", 240.0f, 350.0f, false);
        const uint64_t kckId = doc.addNode(reg, "inst.drum_kick", 460.0f, 80.0f, false);
        const uint64_t snrId = doc.addNode(reg, "inst.drum_snare", 460.0f, 220.0f, false);
        const uint64_t hatId = doc.addNode(reg, "inst.drum_hihat", 460.0f, 360.0f, false);
        const uint64_t mixId = doc.addNode(reg, "util.mixer4", 700.0f, 160.0f, false);
        const uint64_t shpId = doc.addNode(reg, "fx.transient_shaper", 900.0f, 160.0f, false);
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 1120.0f, 160.0f, false);

        doc.setNodeParam(snrDiv, "multOrSwing", 4.0f, false);
        doc.setNodeParam(hatDiv, "multOrSwing", 2.0f, false);
        doc.setNodeParam(mixId, "ch1", 0.55f, false);
        doc.setNodeParam(mixId, "ch2", 0.40f, false);
        doc.setNodeParam(mixId, "ch3", 0.30f, false);
        doc.setNodeParam(outId, "gain", 0.65f, false);

        doc.addCable(core::SignalType::Midi, midiId, 0, noteCv, 0, false);
        doc.addCable(core::SignalType::CV, noteCv, 2, kckId, 0, false);
        doc.addCable(core::SignalType::CV, clkId, 0, grvId, 0, false);
        doc.addCable(core::SignalType::CV, clkId, 0, snrDiv, 0, false);
        doc.addCable(core::SignalType::CV, clkId, 0, hatDiv, 0, false);
        doc.addCable(core::SignalType::CV, grvId, 2, kckId, 0, false);
        doc.addCable(core::SignalType::CV, snrDiv, 0, snrId, 0, false);
        doc.addCable(core::SignalType::CV, hatDiv, 0, hatId, 0, false);
        doc.addCable(core::SignalType::Audio, kckId, 0, mixId, 0, false);
        doc.addCable(core::SignalType::Audio, snrId, 0, mixId, 1, false);
        doc.addCable(core::SignalType::Audio, hatId, 0, mixId, 2, false);
        doc.addCable(core::SignalType::Audio, mixId, 0, shpId, 0, false);
        doc.addCable(core::SignalType::Audio, mixId, 0, shpId, 1, false);
        doc.addCable(core::SignalType::Audio, shpId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, shpId, 1, outId, 1, false);

        constexpr uint32_t kAcc = 0xfff59e0bu;
        doc.addSceneWidget(makeKnob6B2(doc.allocateId(), "Pulses", 36, 68, kAcc, grvId, "pulses", "pulses", 0, 1.0f, 16.0f, 5.0f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B2(doc.allocateId(), "Attack", 148, 68, kAcc, shpId, "attack", "atk", 1, -1.0f, 1.0f, 0.35f, 1.0f, ""), false);
        addPanelChrome6B2(doc, "GROOVE CIRCLE ANALOG KIT — Euclidean Circle + 909 Drums", kAcc, true);
        return true;
    }

    if (id == "buchla_westcoast_lpg") {
        doc.meta() = {"fac6b_buchla", "Buchla West-Coast LPG", "Plugit 6B Pro", "Pluck", "instrument"};
        doc.exportConfig().pluginName = "BuchlaWestCoastLPG";
        doc.exportConfig().isSynth = true;
        doc.exportConfig().needsMidiInput = true;

        const uint64_t midiId = doc.addNode(reg, "core.midi_in", 60.0f, 40.0f, false);
        const uint64_t turId = doc.addNode(reg, "midi.turing_machine", 60.0f, 160.0f, false);
        const uint64_t cvId = doc.addNode(reg, "midi.note_to_cv", 240.0f, 160.0f, false);
        const uint64_t oscId = doc.addNode(reg, "osc.basic", 420.0f, 160.0f, false);
        const uint64_t fldId = doc.addNode(reg, "fx.wavefolder_pro", 600.0f, 160.0f, false);
        const uint64_t lpgId = doc.addNode(reg, "flt.lpg_vactrol", 790.0f, 160.0f, false);
        const uint64_t bbdId = doc.addNode(reg, "fx.bbd_delay", 980.0f, 160.0f, false);
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 1180.0f, 160.0f, false);

        doc.addCable(core::SignalType::Midi, midiId, 0, turId, 0, false);
        doc.addCable(core::SignalType::Midi, turId, 0, cvId, 0, false);
        doc.addCable(core::SignalType::CV, cvId, 0, oscId, 0, false);
        doc.addCable(core::SignalType::Audio, oscId, 0, fldId, 0, false);
        doc.addCable(core::SignalType::Audio, fldId, 0, lpgId, 0, false);
        doc.addCable(core::SignalType::CV, turId, 1, lpgId, 1, false);
        doc.addCable(core::SignalType::Audio, lpgId, 0, bbdId, 0, false);
        doc.addCable(core::SignalType::Audio, lpgId, 0, bbdId, 1, false);
        doc.addCable(core::SignalType::Audio, bbdId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, bbdId, 1, outId, 1, false);

        constexpr uint32_t kAcc = 0xff22d3eeu;
        doc.addSceneWidget(makeKnob6B2(doc.allocateId(), "Turing Lock", 36, 68, kAcc, turId, "probOrRule", "lock", 0, 0.0f, 1.0f, 0.72f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B2(doc.allocateId(), "Wavefolds", 148, 68, kAcc, fldId, "folds", "folds", 1, 1.0f, 10.0f, 3.2f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B2(doc.allocateId(), "LPG Ring", 260, 68, kAcc, lpgId, "resOrRing", "lpgRing", 2, 0.0f, 0.98f, 0.55f, 1.0f, ""), false);
        addPanelChrome6B2(doc, "BUCHLA WEST-COAST LPG — Turing + Wavefolder + Vactrol", kAcc, true);
        return true;
    }

    if (id == "mastering_lr4_console") {
        doc.meta() = {"fac6b_master_lr4", "Mastering LR4 Console", "Plugit 6B Pro", "Mastering", "effect"};
        doc.exportConfig().pluginName = "MasteringLR4Console";
        doc.exportConfig().isSynth = false;

        const uint64_t inId = doc.addNode(reg, "core.audio_in", 60.0f, 160.0f, false);
        const uint64_t eqId = doc.addNode(reg, "flt.parametric_eq4", 250.0f, 160.0f, false);
        const uint64_t mbId = doc.addNode(reg, "fx.multiband_comp", 460.0f, 160.0f, false);
        const uint64_t tapId = doc.addNode(reg, "fx.tape_sat", 670.0f, 160.0f, false);
        const uint64_t limId = doc.addNode(reg, "fx.brickwall_limiter", 870.0f, 160.0f, false);
        const uint64_t lufsId = doc.addNode(reg, "ana.lufs_meter", 1070.0f, 160.0f, false);
        const uint64_t dithId = doc.addNode(reg, "sys.dither_tpdf", 1270.0f, 160.0f, false);
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 1470.0f, 160.0f, false);

        doc.addCable(core::SignalType::Audio, inId, 0, eqId, 0, false);
        doc.addCable(core::SignalType::Audio, inId, 1, eqId, 1, false);
        doc.addCable(core::SignalType::Audio, eqId, 0, mbId, 0, false);
        doc.addCable(core::SignalType::Audio, eqId, 1, mbId, 1, false);
        doc.addCable(core::SignalType::Audio, mbId, 0, tapId, 0, false);
        doc.addCable(core::SignalType::Audio, mbId, 1, tapId, 1, false);
        doc.addCable(core::SignalType::Audio, tapId, 0, limId, 0, false);
        doc.addCable(core::SignalType::Audio, tapId, 1, limId, 1, false);
        doc.addCable(core::SignalType::Audio, limId, 0, lufsId, 0, false);
        doc.addCable(core::SignalType::Audio, limId, 1, lufsId, 1, false);
        doc.addCable(core::SignalType::Audio, lufsId, 0, dithId, 0, false);
        doc.addCable(core::SignalType::Audio, lufsId, 1, dithId, 1, false);
        doc.addCable(core::SignalType::Audio, dithId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, dithId, 1, outId, 1, false);

        doc.setNodeParam(limId, "gainDb", 2.0f, false);
        doc.setNodeParam(limId, "ceilingDb", -0.3f, false);
        doc.setNodeParam(limId, "releaseMs", 65.0f, false);

        constexpr uint32_t kAcc = 0xff34d399u;
        doc.addSceneWidget(makeKnob6B2(doc.allocateId(), "Low Shelf", 36, 68, kAcc, eqId, "g1", "lowDb", 0, -15.0f, 15.0f, 0.0f, 1.0f, "dB"), false);
        doc.addSceneWidget(makeKnob6B2(doc.allocateId(), "High Shelf", 148, 68, kAcc, eqId, "g4", "hiDb", 1, -15.0f, 15.0f, 0.0f, 1.0f, "dB"), false);
        doc.addSceneWidget(makeKnob6B2(doc.allocateId(), "Lim Drive", 260, 68, kAcc, limId, "gainDb", "limDrive", 2, 0.0f, 18.0f, 2.0f, 1.0f, "dB"), false);
        doc.addSceneWidget(makeKnob6B2(doc.allocateId(), "Lim Ceil", 372, 68, kAcc, limId, "ceilingDb", "limCeil", 3, -6.0f, 0.0f, -0.3f, 1.0f, "dB"), false);
        doc.addSceneWidget(makeKnob6B2(doc.allocateId(), "Lim Rel", 36, 198, kAcc, limId, "releaseMs", "limRel", 4, 5.0f, 400.0f, 65.0f, 0.6f, "ms"), false);
        addPanelChrome6B2(doc, "MASTERING LR4 CONSOLE — 4-Band EQ + Multiband + LUFS + TPDF", kAcc, false);
        return true;
    }

    if (id == "clip_track_live_rig") {
        doc.meta() = {"fac6b_clip_rig", "Clip Track 64-Slot Live Rig", "Plugit 6B Pro", "Live", "instrument"};
        doc.exportConfig().pluginName = "ClipTrackLiveRig";
        doc.exportConfig().isSynth = true;
        doc.exportConfig().needsMidiInput = true;

        const uint64_t midiId = doc.addNode(reg, "core.midi_in", 40.0f, 40.0f, false);
        const uint64_t noteCv = doc.addNode(reg, "midi.note_to_cv", 220.0f, 40.0f, false);
        const uint64_t clpId = doc.addNode(reg, "sampler.clip_track", 80.0f, 140.0f, false);
        const uint64_t slcId = doc.addNode(reg, "sampler.slicer", 80.0f, 320.0f, false);
        const uint64_t xfId = doc.addNode(reg, "route.crossfader_eq", 340.0f, 180.0f, false);
        const uint64_t tdId = doc.addNode(reg, "fx.tape_damage", 560.0f, 180.0f, false);
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 780.0f, 180.0f, false);

        doc.addCable(core::SignalType::Midi, midiId, 0, noteCv, 0, false);
        doc.addCable(core::SignalType::CV, noteCv, 2, slcId, 2, false);
        doc.addCable(core::SignalType::Audio, clpId, 0, xfId, 0, false);
        doc.addCable(core::SignalType::Audio, clpId, 1, xfId, 1, false);
        doc.addCable(core::SignalType::Audio, slcId, 0, xfId, 2, false);
        doc.addCable(core::SignalType::Audio, slcId, 0, xfId, 3, false);
        doc.addCable(core::SignalType::Audio, xfId, 0, tdId, 0, false);
        doc.addCable(core::SignalType::Audio, xfId, 1, tdId, 1, false);
        doc.addCable(core::SignalType::Audio, tdId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, tdId, 1, outId, 1, false);

        constexpr uint32_t kAcc = 0xff22d3eeu;
        doc.addSceneWidget(makeKnob6B2(doc.allocateId(), "Clip Slot", 36, 68, kAcc, clpId, "activeSlot", "slot", 0, 0.0f, 63.0f, 0.0f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B2(doc.allocateId(), "Crossfader", 148, 68, kAcc, xfId, "select", "xfade", 1, 0.0f, 1.0f, 0.25f, 1.0f, ""), false);
        addPanelChrome6B2(doc, "CLIP TRACK LIVE RIG — 64-Slot Matrix + Beat Slicer + Tape Wear", kAcc, true);
        return true;
    }

    if (id == "vocoder_16_choir") {
        doc.meta() = {"fac6b_vocoder", "Vocoder 16-Channel Choir", "Plugit 6B Pro", "Vocal", "instrument"};
        doc.exportConfig().pluginName = "Vocoder16Choir";
        doc.exportConfig().isSynth = true;

        const uint64_t oscId = doc.addNode(reg, "osc.supersaw", 80.0f, 140.0f, false);
        const uint64_t modIn = doc.addNode(reg, "core.audio_in", 80.0f, 320.0f, false);
        const uint64_t vocId = doc.addNode(reg, "fx.vocoder_16", 320.0f, 160.0f, false);
        const uint64_t phsId = doc.addNode(reg, "fx.phaser_allpass", 540.0f, 160.0f, false);
        const uint64_t dlyId = doc.addNode(reg, "fx.multitap_delay", 740.0f, 160.0f, false);
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 960.0f, 160.0f, false);

        doc.addCable(core::SignalType::Audio, oscId, 0, vocId, 0, false);
        doc.addCable(core::SignalType::Audio, modIn, 0, vocId, 1, false);
        doc.addCable(core::SignalType::Audio, vocId, 0, phsId, 0, false);
        doc.addCable(core::SignalType::Audio, phsId, 0, dlyId, 0, false);
        doc.addCable(core::SignalType::Audio, phsId, 0, dlyId, 1, false);
        doc.addCable(core::SignalType::Audio, dlyId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, dlyId, 1, outId, 1, false);

        constexpr uint32_t kAcc = 0xffa78bfau;
        doc.addSceneWidget(makeKnob6B2(doc.allocateId(), "Supersaw Det", 36, 68, kAcc, oscId, "detune", "det", 0, 0.0f, 1.0f, 0.4f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B2(doc.allocateId(), "Delay Mix", 148, 68, kAcc, dlyId, "mix", "dlyMix", 1, 0.0f, 1.0f, 0.35f, 1.0f, ""), false);
        addPanelChrome6B2(doc, "VOCODER 16-CHANNEL CHOIR — Supersaw + 16-Band + 8-Stage Phaser", kAcc, true);
        return true;
    }

    if (id == "eurorack_19param_studio") {
        doc.meta() = {"fac6b_eurorack", "Eurorack 19-Param Studio", "Plugit 6B Pro", "Modular", "instrument"};
        doc.exportConfig().pluginName = "Eurorack19Param";
        doc.exportConfig().isSynth = true;

        doc.exportConfig().needsMidiInput = true;
        const uint64_t rckNode = doc.addNode(reg, "mod.rack_canvas", 80.0f, 340.0f, false);
        const uint64_t midiId = doc.addNode(reg, "core.midi_in", 40.0f, 80.0f, false);
        const uint64_t cvId = doc.addNode(reg, "midi.note_to_cv", 160.0f, 80.0f, false);
        const uint64_t lfoId = doc.addNode(reg, "mod.lfo_wide", 80.0f, 220.0f, false);
        const uint64_t oscId = doc.addNode(reg, "osc.basic", 280.0f, 160.0f, false);
        const uint64_t envId = doc.addNode(reg, "mod.adsr", 280.0f, 280.0f, false);
        const uint64_t fltId = doc.addNode(reg, "flt.diode_ladder", 480.0f, 160.0f, false);
        const uint64_t vcaId = doc.addNode(reg, "util.gain", 600.0f, 160.0f, false);
        const uint64_t revId = doc.addNode(reg, "fx.reverb", 730.0f, 160.0f, false);
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 890.0f, 160.0f, false);
        doc.setNodeParam(oscId, "freqHz", 261.63f, false);
        doc.setNodeParam(oscId, "waveform", 2.0f, false);
        doc.setNodeParam(oscId, "level", 0.78f, false);
        doc.setNodeParam(lfoId, "rateHz", 1.6f, false);
        doc.setNodeParam(lfoId, "depth", 0.42f, false);
        doc.setNodeParam(fltId, "cutoffHz", 950.0f, false);
        doc.setNodeParam(fltId, "resonance", 0.52f, false);
        doc.setNodeParam(fltId, "drive", 1.8f, false);
        doc.setNodeParam(envId, "attack", 0.015f, false);
        doc.setNodeParam(envId, "decay", 0.28f, false);
        doc.setNodeParam(envId, "sustain", 0.65f, false);
        doc.setNodeParam(envId, "release", 0.35f, false);
        doc.setNodeParam(vcaId, "gain", 0.0f, false);
        doc.setNodeParam(revId, "size", 0.72f, false);
        doc.setNodeParam(revId, "damp", 0.35f, false);
        doc.setNodeParam(revId, "mix", 0.28f, false);
        doc.setNodeParam(outId, "gain", 0.85f, false);
        (void)rckNode;

        doc.addCable(core::SignalType::Midi, midiId, 0, cvId, 0, false);
        doc.addCable(core::SignalType::CV, cvId, 0, oscId, 0, false);
        doc.addCable(core::SignalType::CV, cvId, 2, envId, 0, false);
        doc.addCable(core::SignalType::CV, lfoId, 0, fltId, 1, false);
        doc.addCable(core::SignalType::Audio, oscId, 0, fltId, 0, false);
        doc.addCable(core::SignalType::Audio, fltId, 0, vcaId, 0, false);
        doc.addCable(core::SignalType::CV, envId, 0, vcaId, 1, false);
        doc.addCable(core::SignalType::Audio, vcaId, 0, revId, 0, false);
        doc.addCable(core::SignalType::Audio, vcaId, 0, revId, 1, false);
        doc.addCable(core::SignalType::Audio, revId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, revId, 1, outId, 1, false);

        SceneWidgetModel rackW;
        rackW.id = doc.allocateId();
        rackW.kind = SceneWidgetKind::RackCanvas;
        rackW.label = "Eurorack Modular Bay";
        rackW.x = 32.0f; rackW.y = 82.0f; rackW.w = 896.0f; rackW.h = 298.0f;
        rackW.rackState.rows = 2;
        rackW.rackState.hpPerRow = 64;
        rackW.rackState.rowHeightPx = 122.0f;
        rackW.rackState.railGapPx = 8.0f;
        rackW.rackState.pxPerHp = 12.0f;
        rackW.rackState.panX = 8.0f;
        rackW.rackState.panY = 4.0f;
        rackW.rackState.zoom = 1.0f;
        rackW.rackState.snapToHp = true;
        rackW.rackState.autoPushOverlap = true;
        rackW.rackState.cableDroop = 0.42f;
        rackW.rackState.modules.push_back({1, "midi.note_to_cv", "MIDI -> CV", "MIDI & Core", 0, 0, 9, 0xff271925u, 0xffff4d6du, cvId,
                                           {{"pitchCv", "Pitch", 1, true, 0.28f, 0.84f}, {"gateCv", "Gate", 1, true, 0.72f, 0.84f}},
                                           {}, false});
        rackW.rackState.modules.push_back({2, "osc.basic", "VCO Basic", "Oscillators", 0, 9, 12, 0xff16202cu, 0xff22d3eeu, oscId,
                                           {{"pitchCv", "Pitch", 1, false, 0.24f, 0.84f}, {"out", "Out", 0, true, 0.76f, 0.84f}},
                                           {{"freqHz", 261.63f}, {"waveform", 2.0f}, {"level", 0.78f}}, false});
        rackW.rackState.modules.push_back({3, "flt.diode_ladder", "Acid Diode 303", "Filters", 0, 21, 13, 0xff16202cu, 0xfff59e0bu, fltId,
                                           {{"in", "In", 0, false, 0.20f, 0.84f}, {"cutoffCv", "Cut", 1, false, 0.50f, 0.84f}, {"out", "Out", 0, true, 0.80f, 0.84f}},
                                           {{"cutoffHz", 950.0f}, {"resonance", 0.52f}, {"drive", 1.8f}}, false});
        rackW.rackState.modules.push_back({4, "util.gain", "VCA Mix", "MIDI & Core", 0, 34, 10, 0xff151e28u, 0xffd8b65au, vcaId,
                                           {{"in", "In", 0, false, 0.22f, 0.84f}, {"modCv", "CV", 1, false, 0.50f, 0.84f}, {"out", "Out", 0, true, 0.78f, 0.84f}},
                                           {{"gain", 0.0f}}, false});
        rackW.rackState.modules.push_back({5, "fx.reverb", "Space Reverb", "Effects", 0, 44, 12, 0xff1d1e2cu, 0xffa78bfau, revId,
                                           {{"inL", "In L", 0, false, 0.20f, 0.84f}, {"inR", "In R", 0, false, 0.40f, 0.84f}, {"outL", "Out L", 0, true, 0.64f, 0.84f}, {"outR", "Out R", 0, true, 0.84f, 0.84f}},
                                           {{"size", 0.72f}, {"damp", 0.35f}, {"mix", 0.28f}}, false});
        rackW.rackState.modules.push_back({6, "core.audio_out", "Stereo Out", "MIDI & Core", 0, 56, 8, 0xff13221eu, 0xff10b981u, outId,
                                           {{"inL", "In L", 0, false, 0.30f, 0.84f}, {"inR", "In R", 0, false, 0.70f, 0.84f}},
                                           {{"gain", 0.85f}}, false});
        rackW.rackState.modules.push_back({7, "mod.lfo_wide", "Multi LFO", "Modulation", 1, 0, 12, 0xff132624u, 0xff34d399u, lfoId,
                                           {{"fmCv", "FM", 1, false, 0.26f, 0.84f}, {"out", "CV", 1, true, 0.74f, 0.84f}},
                                           {{"rateHz", 1.6f}, {"depth", 0.42f}}, false});
        rackW.rackState.modules.push_back({8, "mod.adsr", "ADSR Env", "Modulation", 1, 12, 14, 0xff142522u, 0xff82dca0u, envId,
                                           {{"gateCv", "Gate", 1, false, 0.24f, 0.84f}, {"envOut", "Env", 1, true, 0.76f, 0.84f}},
                                           {{"attack", 0.015f}, {"decay", 0.28f}, {"sustain", 0.65f}, {"release", 0.35f}}, false});
        rackW.rackState.cables.push_back({1, 1, "pitchCv", 2, "pitchCv", 1, 0xff82dca0u});
        rackW.rackState.cables.push_back({2, 1, "gateCv", 8, "gateCv", 1, 0xff82dca0u});
        rackW.rackState.cables.push_back({3, 2, "out", 3, "in", 0, 0xff22d3eeu});
        rackW.rackState.cables.push_back({4, 7, "out", 3, "cutoffCv", 1, 0xff82dca0u});
        rackW.rackState.cables.push_back({5, 3, "out", 4, "in", 0, 0xfff59e0bu});
        rackW.rackState.cables.push_back({6, 8, "envOut", 4, "modCv", 1, 0xff82dca0u});
        rackW.rackState.cables.push_back({7, 4, "out", 5, "inL", 0, 0xffd8b65au});
        rackW.rackState.cables.push_back({8, 4, "out", 5, "inR", 0, 0xffd8b65au});
        rackW.rackState.cables.push_back({9, 5, "outL", 6, "inL", 0, 0xffa78bfau});
        rackW.rackState.cables.push_back({10, 5, "outR", 6, "inR", 0, 0xffa78bfau});
        rackW.rackState.nextModuleId = 9;
        rackW.rackState.nextCableId = 11;
        doc.addSceneWidget(std::move(rackW), false);
        addPanelChrome6B2(doc, "EURORACK STUDIO — '+ Module' Add • Drag Jacks to Patch • Turn Knobs", 0xff22d3eeu, true);
        return true;
    }

    return false;
}

} // namespace plugit::model::detail
