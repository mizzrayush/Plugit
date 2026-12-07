#include "plugit/model/FactoryModuleLibrary6B.h"
#include "plugit/model/PatchDocument.h"
#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::model {
namespace {

std::vector<uint32_t> collectPortsOfType(
    const nodes::NodeMetadata* meta,
    core::SignalType sigType,
    bool isOutput)
{
    std::vector<uint32_t> indices;
    if (!meta) return indices;
    uint32_t dirIdx = 0;
    for (const auto& p : meta->ports) {
        if (p.isOutput != isOutput) continue;
        if (p.type == sigType)
            indices.push_back(dirIdx);
        ++dirIdx;
    }
    return indices;
}

bool wireSignalSafe(
    PatchDocument& sub,
    const nodes::NodeRegistry& reg,
    core::SignalType sigType,
    uint64_t srcId,
    uint64_t dstId)
{
    const auto* sn = sub.findNode(srcId);
    const auto* dn = sub.findNode(dstId);
    if (!sn || !dn) return false;
    const auto* sm = reg.find(sn->typeId);
    const auto* dm = reg.find(dn->typeId);
    const auto outs = collectPortsOfType(sm, sigType, true);
    const auto ins = collectPortsOfType(dm, sigType, false);
    if (outs.empty() || ins.empty()) return false;

    if (sigType == core::SignalType::Audio) {
        sub.addCable(sigType, srcId, outs[0], dstId, ins[0], false);
        if (ins.size() >= 2) {
            const uint32_t srcR = (outs.size() >= 2) ? outs[1] : outs[0];
            sub.addCable(sigType, srcId, srcR, dstId, ins[1], false);
        }
        return true;
    }
    sub.addCable(sigType, srcId, outs[0], dstId, ins[0], false);
    return true;
}

void buildPanelKnobsFromRig(
    PatchDocument& sub,
    const FactoryModuleSpec& spec,
    const std::vector<uint64_t>& nodeOrder)
{
    auto& scene = sub.scene();
    scene.panelTitle = spec.name;
    scene.accentColor = spec.accentColorArgb;
    scene.width = 432.0f;
    scene.height = 192.0f;

    int placed = 0;
    constexpr int kMaxWidgets = 5;
    for (uint64_t nid : nodeOrder) {
        if (placed >= kMaxWidgets) break;
        const auto* nm = sub.findNode(nid);
        if (!nm || !nm->processor) continue;
        const auto params = nm->processor->getParameters();
        const int takeForNode = (nid == nodeOrder.front()) ? 3 : 1;
        int taken = 0;
        for (const auto& pd : params) {
            if (placed >= kMaxWidgets || taken >= takeForNode) break;
            if (!pd.id || pd.id[0] == '\0') continue;

            SceneWidgetModel w;
            w.id = sub.allocateId();
            w.kind = SceneWidgetKind::RotaryKnob;
            w.label = pd.displayName ? pd.displayName : pd.id;
            w.x = 14.0f + static_cast<float>(placed) * 82.0f;
            w.y = 34.0f;
            w.w = 74.0f;
            w.h = 90.0f;
            w.accentColor = spec.accentColorArgb;
            w.binding.widgetId = w.id;
            w.binding.targetNodeId = nid;
            w.binding.targetParamName = pd.id;
            w.binding.label = w.label;
            w.binding.minValue = pd.minValue;
            w.binding.maxValue = pd.maxValue;
            w.binding.defaultValue = pd.defaultValue;
            w.binding.dawSlotIndex = placed;
            sub.addSceneWidget(std::move(w), false);
            ++placed;
            ++taken;
        }
    }
}

uint64_t addIfPresent(
    PatchDocument& sub,
    const nodes::NodeRegistry& reg,
    std::string_view preferred,
    std::string_view fallback,
    float x,
    float y)
{
    const std::string chosen = reg.contains(preferred) ? std::string(preferred) : std::string(fallback);
    if (!reg.contains(chosen)) return 0;
    return sub.addNode(reg, chosen, x, y, false);
}

void buildPolySynthBespokeRig(
    PatchDocument& sub,
    const FactoryModuleSpec& spec,
    const nodes::NodeRegistry& reg,
    std::string_view pri)
{
    const uint64_t pmIn = addIfPresent(sub, reg, "poly.midi_in", "sub.in_midi", 30.0f, 120.0f);
    const uint64_t pmOut = addIfPresent(sub, reg, "poly.audio_out", "sub.out_audio", 860.0f, 120.0f);
    const uint64_t n2c = addIfPresent(sub, reg, "midi.note_to_cv", "midi.note_to_cv", 150.0f, 120.0f);
    const uint64_t lfo = addIfPresent(sub, reg, "mod.lfo", "mod.lfo", 150.0f, 250.0f);
    const uint64_t adsr = addIfPresent(sub, reg, "mod.adsr", "mod.adsr", 290.0f, 240.0f);
    const uint64_t osc = addIfPresent(sub, reg, pri, "osc.basic", 290.0f, 95.0f);
    const uint64_t flt = addIfPresent(sub, reg, spec.secondaryNodeTypeId.empty() ? "flt.moog_ladder_nl" : spec.secondaryNodeTypeId, "flt.svf", 450.0f, 100.0f);
    const uint64_t vca = addIfPresent(sub, reg, "util.gain", "util.gain", 600.0f, 110.0f);
    const uint64_t ch = addIfPresent(sub, reg, "fx.chorus", "flt.tilt", 730.0f, 110.0f);

    sub.setNodeParam(lfo, "rateHz", 2.2f, false);
    sub.setNodeParam(adsr, "attack", 0.014f, false);
    sub.setNodeParam(adsr, "decay", 0.29f, false);
    sub.setNodeParam(adsr, "sustain", 0.68f, false);
    sub.setNodeParam(adsr, "release", 0.36f, false);
    sub.setNodeParam(vca, "gain", 0.0f, false);
    sub.setNodeParam(ch, "mix", 0.30f, false);

    wireSignalSafe(sub, reg, core::SignalType::Midi, pmIn, n2c);
    wireSignalSafe(sub, reg, core::SignalType::CV, n2c, osc);
    sub.addCable(core::SignalType::CV, n2c, 1, adsr, 0, false);

    // Connect LFO to filter CV mod if available
    if (const auto* fm = reg.find(sub.findNode(flt) ? sub.findNode(flt)->typeId : ""); fm) {
        const auto fCv = collectPortsOfType(fm, core::SignalType::CV, false);
        if (!fCv.empty())
            sub.addCable(core::SignalType::CV, lfo, 0, flt, fCv[0], false);
    }

    if (!wireSignalSafe(sub, reg, core::SignalType::Audio, osc, flt))
        wireSignalSafe(sub, reg, core::SignalType::Audio, osc, vca);
    else
        wireSignalSafe(sub, reg, core::SignalType::Audio, flt, vca);

    sub.addCable(core::SignalType::CV, adsr, 0, vca, 1, false);
    if (ch != 0 && wireSignalSafe(sub, reg, core::SignalType::Audio, vca, ch)) {
        wireSignalSafe(sub, reg, core::SignalType::Audio, ch, pmOut);
    } else {
        wireSignalSafe(sub, reg, core::SignalType::Audio, vca, pmOut);
    }

    buildPanelKnobsFromRig(sub, spec, {osc, flt, adsr, ch});
}

void buildMonoSynthBespokeRig(
    PatchDocument& sub,
    const FactoryModuleSpec& spec,
    const nodes::NodeRegistry& reg,
    std::string_view pri)
{
    const uint64_t midiIn = addIfPresent(sub, reg, "sub.in_midi", "sub.in_midi", 30.0f, 120.0f);
    const uint64_t outL = addIfPresent(sub, reg, "sub.out_audio", "sub.out_audio", 860.0f, 80.0f);
    const uint64_t outR = addIfPresent(sub, reg, "sub.out_audio", "sub.out_audio", 860.0f, 190.0f);
    const uint64_t n2c = addIfPresent(sub, reg, "midi.note_to_cv", "midi.note_to_cv", 150.0f, 120.0f);
    const uint64_t adsr = addIfPresent(sub, reg, "mod.adsr", "mod.adsr", 280.0f, 235.0f);
    const uint64_t priId = addIfPresent(sub, reg, pri, "osc.basic", 290.0f, 95.0f);
    const std::string secType = spec.secondaryNodeTypeId.empty() ? "fx.chorus" : spec.secondaryNodeTypeId;
    const uint64_t secId = addIfPresent(sub, reg, secType, "flt.svf", 480.0f, 120.0f);
    const bool priIsDrum = (pri.rfind("inst.drum_", 0) == 0);
    const uint64_t vcaId = priIsDrum ? 0 : addIfPresent(sub, reg, "util.gain", "util.gain", 390.0f, 110.0f);
    const uint64_t toneId = addIfPresent(sub, reg, "flt.tilt", "util.gain", 630.0f, 100.0f);
    const uint64_t outTrim = addIfPresent(sub, reg, "fx.limiter", "util.gain", 750.0f, 100.0f);

    sub.setNodeParam(adsr, "attack", 0.010f, false);
    sub.setNodeParam(adsr, "decay", 0.260f, false);
    sub.setNodeParam(adsr, "sustain", 0.65f, false);
    sub.setNodeParam(adsr, "release", 0.310f, false);
    if (vcaId != 0)
        sub.setNodeParam(vcaId, "gain", 0.0f, false);

    wireSignalSafe(sub, reg, core::SignalType::Midi, midiIn, n2c);
    sub.addCable(core::SignalType::CV, n2c, 1, adsr, 0, false);

    auto wireControlSource = [&](uint64_t targetId) {
        if (targetId == 0) return;
        const auto* tMeta = reg.find(sub.findNode(targetId) ? sub.findNode(targetId)->typeId : "");
        if (!collectPortsOfType(tMeta, core::SignalType::Midi, false).empty()) {
            wireSignalSafe(sub, reg, core::SignalType::Midi, midiIn, targetId);
        } else {
            wireSignalSafe(sub, reg, core::SignalType::CV, n2c, targetId);
            const auto cvIns = collectPortsOfType(tMeta, core::SignalType::CV, false);
            if (cvIns.size() >= 2)
                sub.addCable(core::SignalType::CV, n2c, 1, targetId, cvIns[1], false);
        }
    };
    wireControlSource(priId);

    const auto* secMeta = reg.find(sub.findNode(secId) ? sub.findNode(secId)->typeId : "");
    const bool secHasAudioIn = !collectPortsOfType(secMeta, core::SignalType::Audio, false).empty();
    const bool secHasAudioOut = !collectPortsOfType(secMeta, core::SignalType::Audio, true).empty();
    if (secId != 0 && !secHasAudioIn)
        wireControlSource(secId);

    uint64_t tail = priId;
    if (vcaId != 0 && wireSignalSafe(sub, reg, core::SignalType::Audio, priId, vcaId)) {
        sub.addCable(core::SignalType::CV, adsr, 0, vcaId, 1, false);
        tail = vcaId;
    }

    auto chainIfAudio = [&](uint64_t nextNode) {
        if (nextNode != 0 && wireSignalSafe(sub, reg, core::SignalType::Audio, tail, nextNode)) {
            const auto* nm = sub.findNode(nextNode);
            const auto* mm = nm ? reg.find(nm->typeId) : nullptr;
            if (!collectPortsOfType(mm, core::SignalType::Audio, true).empty())
                tail = nextNode;
        }
    };
    if (secHasAudioIn) {
        chainIfAudio(secId);
    } else if (secId != 0 && secHasAudioOut) {
        // Parallel drum/voice generator: sum secId alongside priId into the first downstream audio node
        const uint64_t mixTarget = (toneId != 0) ? toneId : ((outTrim != 0) ? outTrim : outL);
        chainIfAudio(toneId);
        if (mixTarget != 0)
            wireSignalSafe(sub, reg, core::SignalType::Audio, secId, mixTarget);
        chainIfAudio(outTrim);
        goto finalize_mono_outs;
    }
    chainIfAudio(toneId);
    chainIfAudio(outTrim);

finalize_mono_outs:

    const auto* tm = reg.find(sub.findNode(tail)->typeId);
    const auto tOuts = collectPortsOfType(tm, core::SignalType::Audio, true);
    if (!tOuts.empty()) {
        sub.addCable(core::SignalType::Audio, tail, tOuts[0], outL, 0, false);
        sub.addCable(core::SignalType::Audio, tail, (tOuts.size() >= 2 ? tOuts[1] : tOuts[0]), outR, 0, false);
    }

    buildPanelKnobsFromRig(sub, spec, {priId, secId, toneId, adsr});
}

void buildStereoChainBespokeRig(
    PatchDocument& sub,
    const FactoryModuleSpec& spec,
    const nodes::NodeRegistry& reg,
    std::string_view pri,
    std::string_view preStage,
    std::string_view postStage)
{
    const uint64_t inL = addIfPresent(sub, reg, "sub.in_audio", "sub.in_audio", 30.0f, 80.0f);
    const uint64_t inR = addIfPresent(sub, reg, "sub.in_audio", "sub.in_audio", 30.0f, 190.0f);
    const uint64_t outL = addIfPresent(sub, reg, "sub.out_audio", "sub.out_audio", 860.0f, 80.0f);
    const uint64_t outR = addIfPresent(sub, reg, "sub.out_audio", "sub.out_audio", 860.0f, 190.0f);

    const uint64_t preId = addIfPresent(sub, reg, preStage, "util.gain", 170.0f, 110.0f);
    const uint64_t priId = addIfPresent(sub, reg, pri, "util.gain", 340.0f, 110.0f);
    const std::string secType = spec.secondaryNodeTypeId.empty() ? "flt.tilt" : spec.secondaryNodeTypeId;
    const uint64_t secId = addIfPresent(sub, reg, secType, "flt.tilt", 520.0f, 110.0f);
    const uint64_t postId = addIfPresent(sub, reg, postStage, "fx.limiter", 690.0f, 110.0f);

    auto wireFromSubInputs = [&](uint64_t targetId) -> bool {
        const auto* nm = sub.findNode(targetId);
        const auto* mm = nm ? reg.find(nm->typeId) : nullptr;
        const auto ins = collectPortsOfType(mm, core::SignalType::Audio, false);
        if (ins.empty()) return false;
        sub.addCable(core::SignalType::Audio, inL, 0, targetId, ins[0], false);
        if (ins.size() >= 2)
            sub.addCable(core::SignalType::Audio, inR, 0, targetId, ins[1], false);
        return true;
    };

    uint64_t tail = 0;
    auto advanceTail = [&](uint64_t candidate) {
        if (candidate == 0) return;
        const auto* nm = sub.findNode(candidate);
        const auto* mm = nm ? reg.find(nm->typeId) : nullptr;
        if (collectPortsOfType(mm, core::SignalType::Audio, false).empty())
            return;
        if (tail == 0) {
            if (wireFromSubInputs(candidate) && !collectPortsOfType(mm, core::SignalType::Audio, true).empty())
                tail = candidate;
        } else if (wireSignalSafe(sub, reg, core::SignalType::Audio, tail, candidate)) {
            if (!collectPortsOfType(mm, core::SignalType::Audio, true).empty())
                tail = candidate;
        }
    };

    advanceTail(preId);
    advanceTail(priId);
    advanceTail(secId);
    advanceTail(postId);

    if (tail == 0) {
        sub.addCable(core::SignalType::Audio, inL, 0, outL, 0, false);
        sub.addCable(core::SignalType::Audio, inR, 0, outR, 0, false);
    } else {
        const auto* tm = reg.find(sub.findNode(tail)->typeId);
        const auto tOuts = collectPortsOfType(tm, core::SignalType::Audio, true);
        sub.addCable(core::SignalType::Audio, tail, tOuts[0], outL, 0, false);
        sub.addCable(core::SignalType::Audio, tail, (tOuts.size() >= 2 ? tOuts[1] : tOuts[0]), outR, 0, false);
    }

    buildPanelKnobsFromRig(sub, spec, {priId, secId, preId, postId});
}

void buildMidiOrCvBespokeRig(
    PatchDocument& sub,
    const FactoryModuleSpec& spec,
    const nodes::NodeRegistry& reg,
    std::string_view pri,
    bool cvFocus)
{
    const uint64_t inPin = addIfPresent(sub, reg, cvFocus ? "sub.in_cv" : "sub.in_midi",
                                        cvFocus ? "sub.in_cv" : "sub.in_midi", 40.0f, 120.0f);
    const uint64_t priId = addIfPresent(sub, reg, pri, cvFocus ? "mod.lfo" : "midi.arp_pro", 260.0f, 110.0f);
    const std::string secDef = cvFocus ? "mod.slew" : "midi.note_to_cv";
    const std::string secType = spec.secondaryNodeTypeId.empty() ? secDef : spec.secondaryNodeTypeId;
    const uint64_t secId = addIfPresent(sub, reg, secType, secDef, 460.0f, 110.0f);
    const uint64_t auxSlew = addIfPresent(sub, reg, cvFocus ? "mod.slew" : "midi.note_to_cv",
                                          cvFocus ? "mod.slew" : "midi.note_to_cv", 620.0f, 170.0f);
    const uint64_t outPin = addIfPresent(sub, reg, cvFocus ? "sub.out_cv" : "sub.out_midi",
                                         cvFocus ? "sub.out_cv" : "sub.out_midi", 800.0f, 110.0f);

    if (cvFocus) {
        wireSignalSafe(sub, reg, core::SignalType::CV, inPin, priId);
        if (!wireSignalSafe(sub, reg, core::SignalType::CV, priId, secId))
            wireSignalSafe(sub, reg, core::SignalType::CV, priId, outPin);
        else if (!wireSignalSafe(sub, reg, core::SignalType::CV, secId, auxSlew)
                 || !wireSignalSafe(sub, reg, core::SignalType::CV, auxSlew, outPin))
            wireSignalSafe(sub, reg, core::SignalType::CV, secId, outPin);
    } else {
        wireSignalSafe(sub, reg, core::SignalType::Midi, inPin, priId);
        if (wireSignalSafe(sub, reg, core::SignalType::Midi, priId, secId))
            wireSignalSafe(sub, reg, core::SignalType::Midi, secId, outPin);
        else
            wireSignalSafe(sub, reg, core::SignalType::Midi, priId, outPin);
        if (auxSlew != 0 && wireSignalSafe(sub, reg, core::SignalType::Midi, priId, auxSlew)) {
            const uint64_t cvOut = addIfPresent(sub, reg, "sub.out_cv", "sub.out_cv", 800.0f, 210.0f);
            wireSignalSafe(sub, reg, core::SignalType::CV, auxSlew, cvOut);
        }
    }

    buildPanelKnobsFromRig(sub, spec, {priId, secId, auxSlew});
}

} // namespace

bool buildBespokeFactorySubgraph(
    PatchDocument& sub,
    const FactoryModuleSpec& spec,
    const nodes::NodeRegistry& reg,
    bool isPolyVoice,
    std::string_view pri)
{
    if (isPolyVoice) {
        buildPolySynthBespokeRig(sub, spec, reg, pri);
        return true;
    }

    if (pri.rfind("inst.", 0) == 0 || pri.rfind("osc.", 0) == 0) {
        buildMonoSynthBespokeRig(sub, spec, reg, pri);
        return true;
    }

    if (spec.packId == "pack_spatial") {
        buildStereoChainBespokeRig(sub, spec, reg, pri, "flt.dc_block", "fx.limiter");
        return true;
    }
    if (spec.packId == "pack_tape_delays") {
        buildStereoChainBespokeRig(sub, spec, reg, pri, "fx.saturator", "flt.tilt");
        return true;
    }
    if (spec.packId == "pack_spectral_sat") {
        buildStereoChainBespokeRig(sub, spec, reg, pri, "util.gain", "fx.limiter");
        return true;
    }
    if (spec.packId == "pack_mastering") {
        buildStereoChainBespokeRig(sub, spec, reg, pri, "flt.dc_block", "ana.lufs_meter");
        return true;
    }

    if (pri.rfind("midi.", 0) == 0 || pri.rfind("seq.", 0) == 0
        || pri.rfind("comp.", 0) == 0 || pri == "ui.scala_keyboard") {
        buildMidiOrCvBespokeRig(sub, spec, reg, pri, false);
        return true;
    }
    if (pri.rfind("mod.", 0) == 0) {
        buildMidiOrCvBespokeRig(sub, spec, reg, pri, true);
        return true;
    }

    // Utility / routing / wireless / Datit modules with audio ports get full stereo studio chain
    buildStereoChainBespokeRig(sub, spec, reg, pri, "util.gain", "fx.limiter");
    return true;
}

} // namespace plugit::model
