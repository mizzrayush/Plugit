#include "plugit/model/PatchDocument.h"
#include "plugit/model/ShowcasePanelBuilder.h"
#include <algorithm>
#include <vector>

namespace plugit::model::detail {
namespace {

SceneWidgetModel makeKnob6B(uint64_t wid, std::string label, float x, float y, uint32_t accent,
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

void addChrome6B(PatchDocument& doc, uint64_t scopeId, std::string title, uint32_t accent, bool includeKeyboard)
{
    ShowcasePanelBuilder::polishLegacyChrome(doc, scopeId, title, accent, includeKeyboard, false);
}

bool loadShowcasePart1(PatchDocument& doc, const std::string& id, const nodes::NodeRegistry& reg)
{
    if (id == "poly_convolver_studio") {
        doc.meta() = {"fac6b_poly_conv", "Poly Convolver Studio", "Plugit 6B Pro", "Synth", "instrument"};
        doc.exportConfig().pluginName = "PolyConvolverStudio";
        doc.exportConfig().pluginCode = "Pc6b";
        doc.exportConfig().isSynth = true;
        doc.exportConfig().needsMidiInput = true;

        const uint64_t midiId = doc.addNode(reg, "core.midi_in", 40.0f, 160.0f, false);
        const uint64_t polyId = doc.addNode(reg, "mod.poly_module", 250.0f, 130.0f, false);
        const uint64_t shaperId = doc.addNode(reg, "fx.waveshaper_curve", 480.0f, 130.0f, false);
        const uint64_t duckId = doc.addNode(reg, "fx.sidechain_ducker", 680.0f, 130.0f, false);
        const uint64_t scId = doc.addNode(reg, "core.sidechain_in", 480.0f, 330.0f, false);
        const uint64_t convId = doc.addNode(reg, "fx.convolver", 880.0f, 130.0f, false);
        const uint64_t fdnId = doc.addNode(reg, "fx.fdn_reverb", 1080.0f, 130.0f, false);
        const uint64_t lufsId = doc.addNode(reg, "ana.lufs_meter", 1280.0f, 130.0f, false);
        const uint64_t tapId = doc.addNode(reg, "util.scope_tap", 1470.0f, 130.0f, false);
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 1660.0f, 130.0f, false);

        doc.setNodeParam(polyId, "voices", 16.0f, false);
        doc.setNodeParam(shaperId, "drive", 1.8f, false);
        doc.setNodeParam(convId, "mix", 0.25f, false);
        doc.setNodeParam(fdnId, "mix", 0.22f, false);

        if (auto* polyNode = doc.findNode(polyId); polyNode && polyNode->subgraph) {
            auto& sg = *polyNode->subgraph;
            sg.clear(false);
            const uint64_t vInfo = sg.addNode(reg, "poly.voice_info", 40.0f, 140.0f, false);
            const uint64_t oscId = sg.addNode(reg, "osc.basic", 260.0f, 80.0f, false);
            const uint64_t subId = sg.addNode(reg, "osc.sub", 260.0f, 240.0f, false);
            const uint64_t envId = sg.addNode(reg, "mod.adsr", 260.0f, 400.0f, false);
            const uint64_t ladId = sg.addNode(reg, "flt.moog_ladder_nl", 520.0f, 120.0f, false);
            const uint64_t vcaId = sg.addNode(reg, "util.gain", 740.0f, 160.0f, false);
            const uint64_t pOut = sg.addNode(reg, "poly.audio_out", 960.0f, 160.0f, false);
            sg.setNodeParam(oscId, "waveform", 2.0f, false);
            sg.setNodeParam(subId, "level", 0.35f, false);
            sg.setNodeParam(ladId, "cutoffHz", 2200.0f, false);
            sg.setNodeParam(vcaId, "gain", 0.0f, false);

            sg.addCable(core::SignalType::CV, vInfo, 0, oscId, 0, false);
            sg.addCable(core::SignalType::CV, vInfo, 0, subId, 0, false);
            sg.addCable(core::SignalType::CV, vInfo, 2, envId, 0, false);
            sg.addCable(core::SignalType::Audio, oscId, 0, ladId, 0, false);
            sg.addCable(core::SignalType::Audio, subId, 0, ladId, 0, false);
            sg.addCable(core::SignalType::CV, envId, 0, ladId, 1, false);
            sg.addCable(core::SignalType::Audio, ladId, 0, vcaId, 0, false);
            sg.addCable(core::SignalType::CV, envId, 0, vcaId, 1, false);
            sg.addCable(core::SignalType::Audio, vcaId, 0, pOut, 0, false);
            sg.addCable(core::SignalType::Audio, vcaId, 0, pOut, 1, false);
        }

        doc.addCable(core::SignalType::Midi, midiId, 0, polyId, 0, false);
        doc.addCable(core::SignalType::Audio, polyId, 0, shaperId, 0, false);
        doc.addCable(core::SignalType::Audio, shaperId, 0, duckId, 0, false);
        doc.addCable(core::SignalType::Audio, polyId, 1, duckId, 1, false);
        doc.addCable(core::SignalType::Audio, scId, 0, duckId, 2, false);
        doc.addCable(core::SignalType::Audio, duckId, 0, convId, 0, false);
        doc.addCable(core::SignalType::Audio, duckId, 1, convId, 1, false);
        doc.addCable(core::SignalType::Audio, convId, 0, fdnId, 0, false);
        doc.addCable(core::SignalType::Audio, convId, 1, fdnId, 1, false);
        doc.addCable(core::SignalType::Audio, fdnId, 0, lufsId, 0, false);
        doc.addCable(core::SignalType::Audio, fdnId, 1, lufsId, 1, false);
        doc.addCable(core::SignalType::Audio, lufsId, 0, tapId, 0, false);
        doc.addCable(core::SignalType::Audio, tapId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, lufsId, 1, outId, 1, false);

        constexpr uint32_t kAcc = 0xff22d3eeu;
        doc.addSceneWidget(makeKnob6B(doc.allocateId(), "Voices", 36, 68, kAcc, polyId, "voices", "voices", 0, 1.0f, 32.0f, 16.0f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B(doc.allocateId(), "Drive", 148, 68, kAcc, shaperId, "drive", "drive", 1, 1.0f, 10.0f, 1.8f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B(doc.allocateId(), "SC Depth", 260, 68, kAcc, duckId, "ratio", "scRatio", 2, 1.0f, 12.0f, 4.0f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B(doc.allocateId(), "IR Mix", 372, 68, kAcc, convId, "mix", "convMix", 3, 0.0f, 1.0f, 0.25f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B(doc.allocateId(), "FDN Size", 36, 200, kAcc, fdnId, "size", "fdnSize", 4, 0.1f, 1.0f, 0.72f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B(doc.allocateId(), "FDN Mix", 148, 200, kAcc, fdnId, "mix", "fdnMix", 5, 0.0f, 1.0f, 0.22f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B(doc.allocateId(), "Master", 260, 200, kAcc, outId, "gain", "master", 6, 0.0f, 2.0f, 0.85f, 1.0f, ""), false);
        addChrome6B(doc, tapId, "POLY CONVOLVER STUDIO — 32v + Sidechain + IR + FDN", kAcc, true);
        return true;
    }

    if (id == "parallel_shimmer_pad") {
        doc.meta() = {"fac6b_par_shim", "Parallel Shimmer Pad", "Plugit 6B Pro", "Pad", "instrument"};
        doc.exportConfig().pluginName = "ParallelShimmerPad";
        doc.exportConfig().isSynth = true;

        doc.exportConfig().needsMidiInput = true;
        const uint64_t midiId = doc.addNode(reg, "core.midi_in", 40.0f, 80.0f, false);
        const uint64_t cvId = doc.addNode(reg, "midi.note_to_cv", 160.0f, 80.0f, false);
        const uint64_t oscId = doc.addNode(reg, "osc.supersaw", 80.0f, 160.0f, false);
        const uint64_t envId = doc.addNode(reg, "mod.adsr", 200.0f, 260.0f, false);
        const uint64_t vcaId = doc.addNode(reg, "util.gain", 300.0f, 220.0f, false);
        const uint64_t parId = doc.addNode(reg, "mod.parallel_module", 400.0f, 140.0f, false);
        const uint64_t fmtId = doc.addNode(reg, "flt.formant_vowel", 600.0f, 140.0f, false);
        const uint64_t shimId = doc.addNode(reg, "fx.shimmer_fdn", 810.0f, 140.0f, false);
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 1040.0f, 140.0f, false);
        doc.setNodeParam(vcaId, "gain", 0.0f, false);
        doc.setNodeParam(parId, "copies", 8.0f, false);
        doc.setNodeParam(parId, "spread", 0.42f, false);
        doc.addNode(reg, "poly.voice_stack", 400.0f, 340.0f, false);

        doc.addCable(core::SignalType::Midi, midiId, 0, cvId, 0, false);
        doc.addCable(core::SignalType::CV, cvId, 0, oscId, 0, false);
        doc.addCable(core::SignalType::CV, cvId, 2, envId, 0, false);
        doc.addCable(core::SignalType::Audio, oscId, 0, vcaId, 0, false);
        doc.addCable(core::SignalType::CV, envId, 0, vcaId, 1, false);
        doc.addCable(core::SignalType::Audio, vcaId, 0, parId, 1, false);
        doc.addCable(core::SignalType::Audio, vcaId, 0, parId, 2, false);
        doc.addCable(core::SignalType::Audio, parId, 0, fmtId, 0, false);
        doc.addCable(core::SignalType::Audio, fmtId, 0, shimId, 0, false);
        doc.addCable(core::SignalType::Audio, parId, 1, shimId, 1, false);
        doc.addCable(core::SignalType::Audio, shimId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, shimId, 1, outId, 1, false);

        constexpr uint32_t kAcc = 0xffa78bfau;
        doc.addSceneWidget(makeKnob6B(doc.allocateId(), "Copies", 36, 68, kAcc, parId, "copies", "copies", 0, 1.0f, 32.0f, 8.0f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B(doc.allocateId(), "Vowel", 148, 68, kAcc, fmtId, "vowel", "vowel", 1, 0.0f, 4.0f, 0.5f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B(doc.allocateId(), "Shimmer", 260, 68, kAcc, shimId, "mix", "shimMix", 2, 0.0f, 1.0f, 0.45f, 1.0f, ""), false);
        addChrome6B(doc, 0, "PARALLEL SHIMMER PAD — 8x Unison + Vowel Formant + Shimmer", kAcc, true);
        return true;
    }

    if (id == "wireless_bus_dub_rack") {
        doc.meta() = {"fac6b_wire_dub", "Wireless Bus Dub Rack", "Plugit 6B Pro", "Effect", "effect"};
        doc.exportConfig().pluginName = "WirelessBusDub";
        doc.exportConfig().isSynth = false;

        const uint64_t inId = doc.addNode(reg, "core.audio_in", 60.0f, 140.0f, false);
        const uint64_t lfoId = doc.addNode(reg, "mod.lfo_wide", 60.0f, 320.0f, false);
        const uint64_t sndA = doc.addNode(reg, "bus.send_audio", 260.0f, 140.0f, false);
        const uint64_t sndC = doc.addNode(reg, "bus.send_cv", 260.0f, 320.0f, false);
        const uint64_t rcvA = doc.addNode(reg, "bus.recv_audio", 480.0f, 140.0f, false);
        const uint64_t rcvC = doc.addNode(reg, "bus.recv_cv", 480.0f, 320.0f, false);
        const uint64_t tapeId = doc.addNode(reg, "fx.tape_echo", 700.0f, 140.0f, false);
        const uint64_t sprId = doc.addNode(reg, "fx.spring_reverb", 900.0f, 140.0f, false);
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 1120.0f, 140.0f, false);

        doc.addCable(core::SignalType::Audio, inId, 0, sndA, 0, false);
        doc.addCable(core::SignalType::Audio, inId, 1, sndA, 1, false);
        doc.addCable(core::SignalType::CV, lfoId, 0, sndC, 0, false);
        doc.addCable(core::SignalType::Audio, rcvA, 0, tapeId, 0, false);
        doc.addCable(core::SignalType::Audio, rcvA, 1, tapeId, 1, false);
        doc.addCable(core::SignalType::Audio, tapeId, 0, sprId, 0, false);
        doc.addCable(core::SignalType::Audio, tapeId, 1, sprId, 1, false);
        doc.addCable(core::SignalType::Audio, sprId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, sprId, 1, outId, 1, false);
        doc.addCable(core::SignalType::CV, rcvC, 0, tapeId, 2, false);

        constexpr uint32_t kAcc = 0xfff59e0bu;
        doc.addSceneWidget(makeKnob6B(doc.allocateId(), "LFO Curve", 36, 68, kAcc, lfoId, "curve", "curve", 0, 0.0f, 51.0f, 0.0f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B(doc.allocateId(), "Spring", 148, 68, kAcc, sprId, "decay", "sprDec", 1, 0.1f, 0.92f, 0.7f, 1.0f, ""), false);
        addChrome6B(doc, 0, "WIRELESS BUS DUB RACK — BusBank Audio/CV + Tape Echo + Spring", kAcc, false);
        return true;
    }

    if (id == "spectral_freeze_ambient") {
        doc.meta() = {"fac6b_spec_amb", "Spectral Freeze Ambient", "Plugit 6B Pro", "Ambient", "instrument"};
        doc.exportConfig().pluginName = "SpectralFreezeAmb";
        doc.exportConfig().isSynth = true;

        const uint64_t midiId = doc.addNode(reg, "core.midi_in", 40.0f, 140.0f, false);
        const uint64_t noteCv = doc.addNode(reg, "midi.note_to_cv", 180.0f, 140.0f, false);
        const uint64_t addId = doc.addNode(reg, "inst.additive", 380.0f, 140.0f, false);
        const uint64_t frzId = doc.addNode(reg, "fx.spectral_freeze_pro", 590.0f, 140.0f, false);
        const uint64_t psId = doc.addNode(reg, "fx.paul_stretch", 790.0f, 140.0f, false);
        const uint64_t panId = doc.addNode(reg, "flt.spatial_pan", 990.0f, 140.0f, false);
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 1200.0f, 140.0f, false);

        doc.addCable(core::SignalType::Midi, midiId, 0, noteCv, 0, false);
        doc.addCable(core::SignalType::CV, noteCv, 0, addId, 0, false);
        doc.addCable(core::SignalType::CV, noteCv, 2, addId, 1, false);
        doc.addCable(core::SignalType::Audio, addId, 0, frzId, 0, false);
        doc.addCable(core::SignalType::Audio, frzId, 0, psId, 0, false);
        doc.addCable(core::SignalType::Audio, frzId, 0, psId, 1, false);
        doc.addCable(core::SignalType::Audio, psId, 0, panId, 0, false);
        doc.addCable(core::SignalType::Audio, psId, 1, panId, 1, false);
        doc.addCable(core::SignalType::Audio, panId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, panId, 1, outId, 1, false);

        constexpr uint32_t kAcc = 0xff34d399u;
        doc.addSceneWidget(makeKnob6B(doc.allocateId(), "Partials", 36, 68, kAcc, addId, "partials", "partials", 0, 1.0f, 100.0f, 48.0f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B(doc.allocateId(), "Stretch", 148, 68, kAcc, psId, "stretch", "stretch", 1, 1.0f, 64.0f, 12.0f, 0.5f, "x"), false);
        doc.addSceneWidget(makeKnob6B(doc.allocateId(), "3D Angle", 260, 68, kAcc, panId, "angleDeg", "angle", 2, -180.0f, 180.0f, 25.0f, 1.0f, "deg"), false);
        addChrome6B(doc, 0, "SPECTRAL FREEZE AMBIENT — 100 Partials + PaulStretch + 3D Pan", kAcc, true);
        return true;
    }

    if (id == "microtonal_19edo_harp") {
        doc.meta() = {"fac6b_edo19", "Microtonal 19-EDO Harp", "Plugit 6B Pro", "Microtonal", "instrument"};
        doc.exportConfig().pluginName = "Microtonal19Harp";
        doc.exportConfig().isSynth = true;

        doc.exportConfig().needsMidiInput = true;
        const uint64_t midiId = doc.addNode(reg, "core.midi_in", 40.0f, 80.0f, false);
        const uint64_t noteCv = doc.addNode(reg, "midi.note_to_cv", 160.0f, 80.0f, false);
        const uint64_t keysId = doc.addNode(reg, "ui.scala_keyboard", 80.0f, 220.0f, false);
        const uint64_t qId = doc.addNode(reg, "mod.quantizer_edo", 280.0f, 160.0f, false);
        const uint64_t harpId = doc.addNode(reg, "inst.karplus_pro", 480.0f, 160.0f, false);
        const uint64_t pltId = doc.addNode(reg, "fx.plate_reverb", 700.0f, 160.0f, false);
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 920.0f, 160.0f, false);
        doc.setNodeParam(keysId, "edo", 19.0f, false);
        doc.setNodeParam(qId, "edo", 19.0f, false);

        doc.addCable(core::SignalType::Midi, midiId, 0, noteCv, 0, false);
        doc.addCable(core::SignalType::CV, noteCv, 0, qId, 0, false);
        doc.addCable(core::SignalType::CV, noteCv, 2, harpId, 1, false);
        doc.addCable(core::SignalType::CV, keysId, 1, qId, 0, false);
        doc.addCable(core::SignalType::CV, keysId, 2, harpId, 1, false);
        doc.addCable(core::SignalType::Audio, harpId, 0, pltId, 0, false);
        doc.addCable(core::SignalType::Audio, harpId, 0, pltId, 1, false);
        doc.addCable(core::SignalType::Audio, pltId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, pltId, 1, outId, 1, false);

        constexpr uint32_t kAcc = 0xff22d3eeu;
        doc.addSceneWidget(makeKnob6B(doc.allocateId(), "EDO Divs", 36, 68, kAcc, qId, "edo", "edo", 0, 5.0f, 72.0f, 19.0f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B(doc.allocateId(), "Plate", 148, 68, kAcc, pltId, "mix", "plateMix", 1, 0.0f, 1.0f, 0.35f, 1.0f, ""), false);
        addChrome6B(doc, 0, "MICROTONAL 19-EDO HARP — Scala Keyboard + Karplus Waveguide", kAcc, true);
        return true;
    }

    if (id == "tonnetz_adaptive_score") {
        doc.meta() = {"fac6b_tonnetz", "Tonnetz Adaptive Score", "Plugit 6B Pro", "Composition", "instrument"};
        doc.exportConfig().pluginName = "TonnetzAdaptiveScore";
        doc.exportConfig().isSynth = true;

        const uint64_t midiId = doc.addNode(reg, "core.midi_in", 40.0f, 60.0f, false);
        const uint64_t latId = doc.addNode(reg, "comp.chord_lattice", 80.0f, 160.0f, false);
        const uint64_t adpId = doc.addNode(reg, "comp.adaptive_music", 80.0f, 320.0f, false);
        const uint64_t polyId = doc.addNode(reg, "mod.poly_module", 320.0f, 140.0f, false);
        const uint64_t fdnId = doc.addNode(reg, "fx.fdn_reverb", 560.0f, 140.0f, false);
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 800.0f, 140.0f, false);

        doc.exportConfig().needsMidiInput = true;
        doc.addCable(core::SignalType::Midi, midiId, 0, polyId, 0, false);
        doc.addCable(core::SignalType::Midi, latId, 0, polyId, 0, false);
        doc.addCable(core::SignalType::Audio, polyId, 0, fdnId, 0, false);
        doc.addCable(core::SignalType::Audio, polyId, 1, fdnId, 1, false);
        doc.addCable(core::SignalType::Audio, fdnId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, fdnId, 1, outId, 1, false);
        doc.addCable(core::SignalType::CV, adpId, 0, latId, 1, false);

        constexpr uint32_t kAcc = 0xfff472b6u;
        doc.addSceneWidget(makeKnob6B(doc.allocateId(), "Scene State", 36, 68, kAcc, adpId, "targetState", "state", 0, 0.0f, 7.0f, 0.0f, 1.0f, ""), false);
        doc.addSceneWidget(makeKnob6B(doc.allocateId(), "Reverb", 148, 68, kAcc, fdnId, "mix", "revMix", 1, 0.0f, 1.0f, 0.35f, 1.0f, ""), false);
        addChrome6B(doc, 0, "TONNETZ ADAPTIVE SCORE — Neo-Riemannian Lattice + 8-State Score", kAcc, true);
        return true;
    }

    return false;
}

} // namespace

bool loadShowcasePart2(PatchDocument& doc, const std::string& id, const nodes::NodeRegistry& reg);
bool loadShowcasePart3(PatchDocument& doc, const std::string& id, const nodes::NodeRegistry& reg);

void appendPhase6BShowcasePresets(std::vector<FactoryPresetEntry>& out)
{
    out.push_back({"poly_convolver_studio", "Poly Convolver Studio", "6B Pro Synth", "32v Poly Module + Waveshaper + 4x Sidechain Ducker + Convolver + FDN"});
    out.push_back({"parallel_shimmer_pad", "Parallel Shimmer Pad", "6B Pro Pad", "8x Parallel Module + Voice Stack + 5-Band Formant + Shimmer FDN"});
    out.push_back({"wireless_bus_dub_rack", "Wireless Bus Dub Rack", "6B Pro Effect", "Global Audio & CV Wireless BusBank feeding Tape Echo & Spring Reverb"});
    out.push_back({"spectral_freeze_ambient", "Spectral Freeze Ambient", "6B Pro Ambient", "100-Partial Additive + STFT Freeze + PaulStretch + 3D Spatial Panner"});
    out.push_back({"microtonal_19edo_harp", "Microtonal 19-EDO Harp", "6B Pro Synth", "Scala 19-EDO Keys + Karplus-Strong Thiran String + EMT Studio Plate"});
    out.push_back({"tonnetz_adaptive_score", "Tonnetz Adaptive Score", "6B Pro Comp", "Neo-Riemannian Chord Lattice + 8-State Adaptive Music Director"});
    out.push_back({"groove_circle_drums", "Groove Circle Analog Kit", "6B Pro Drums", "Polymetric Euclidean Groove Circle + 8-Track Grid + 909 Kick/Snare/Hat"});
    out.push_back({"buchla_westcoast_lpg", "Buchla West-Coast LPG", "6B Pro Pluck", "Turing Machine Loop + 4x Wavefolder + Vactrol LPG + BBD Delay"});
    out.push_back({"mastering_lr4_console", "Mastering LR4 Console", "6B Pro Master", "Parametric EQ4 + LR4 Multiband Comp + Tape Sat + Limiter + LUFS/TP"});
    out.push_back({"clip_track_live_rig", "Clip Track 64-Slot Live Rig", "6B Pro Live", "8x8 Clip Launcher + Beat Slicer + Crossfader + Tape Damage"});
    out.push_back({"vocoder_16_choir", "Vocoder 16-Channel Choir", "6B Pro Vocal", "Supersaw Carrier + 16-Band Analog Vocoder + 8-Stage Phaser + Multitap"});
    out.push_back({"eurorack_19param_studio", "Eurorack 19-Param Studio", "6B Pro Modular", "19-Param Modular Rack Canvas + 303 Diode Ladder + 52-Curve Wide LFO"});
    out.push_back({"karplus_acoustic_harp", "Karplus Acoustic Harp", "6B Pro Pluck", "Thiran Waveguide Harp + Sympathetic Coupling + Parametric Body EQ + Plate"});
    out.push_back({"dx4_fm_bell_chorus", "DX4 FM Bell Chorus", "6B Pro FM", "8-Algo 4-Op DX FM Bell + Stereo Chorus + Hadamard FDN Concert Hall"});
    out.push_back({"modal_marimba_fdn", "Modal Marimba FDN", "6B Pro Physical", "12-Mode Coupled Resonator Bank + Tunable Mallet + FDN Acoustic Hall"});
    out.push_back({"hilbert_barberpole_fx", "Hilbert Barberpole FX", "6B Pro Effect", "Analytic SSB Frequency Shifter + 8-Stage Allpass Phaser + Shimmer FDN"});
    out.push_back({"turing_poly_markov", "Turing Poly Markov", "6B Pro Generative", "Swing Clock + Markov Scale Melody + 12v Poly Module + Analog BBD Delay"});
    out.push_back({"ms20_diode_acid303", "MS-20 & 303 Acid Duo", "6B Pro Bass", "Cascaded Korg-35 MS-20 Sallen-Key + Acid 303 Diode Ladder Bassline"});
    out.push_back({"drawbar_organ_rotary", "Drawbar Organ Rotary", "6B Pro Keys", "9-Tonewheel B3 Drawbars w/ Foldback + Horn/Drum Doppler Leslie Speaker"});
    out.push_back({"solina_bbd_strings", "Solina BBD Strings", "6B Pro Strings", "6-Osc Ensemble Saw + Triple BBD Chorus + 8-Stage Optical Phaser + Plate"});
}

bool loadPhase6BShowcasePreset(PatchDocument& doc, const std::string& presetId, const nodes::NodeRegistry& registry)
{
    if (loadShowcasePart1(doc, presetId, registry))
        return true;
    if (loadShowcasePart2(doc, presetId, registry))
        return true;
    return loadShowcasePart3(doc, presetId, registry);
}

} // namespace plugit::model::detail
