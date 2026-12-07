#include "plugit/model/FactoryModuleLibrary6B.h"
#include "plugit/model/PatchDocument.h"
#include <algorithm>
#include <array>

namespace plugit::model {

namespace {

bool isSynthVoicePrimary(std::string_view pri) noexcept
{
    return pri.rfind("inst.", 0) == 0 || pri.rfind("osc.", 0) == 0;
}

bool isSequencerOrMidiModule(std::string_view pri) noexcept
{
    return pri.rfind("midi.", 0) == 0 || pri.rfind("seq.", 0) == 0
        || pri.rfind("comp.", 0) == 0 || pri == "ui.scala_keyboard";
}

bool isCvModModule(std::string_view pri) noexcept
{
    return pri.rfind("mod.", 0) == 0;
}

void attachMiniPanelWidgets(
    PatchDocument& subDoc,
    uint64_t nodeId,
    const std::string& label,
    uint32_t accent,
    const core::NodeProcessor* proc,
    int dawStartSlot)
{
    if (!proc) return;
    auto& scene = subDoc.scene();
    scene.panelTitle = label;
    scene.accentColor = accent;
    scene.width = 340.0f;
    scene.height = 176.0f;

    const auto params = proc->getParameters();
    const size_t maxKnobs = std::min<size_t>(4, params.size());
    for (size_t i = 0; i < maxKnobs; ++i) {
        SceneWidgetModel w;
        w.id = subDoc.allocateId();
        w.kind = SceneWidgetKind::RotaryKnob;
        w.label = params[i].displayName ? params[i].displayName : params[i].id;
        w.x = 14.0f + static_cast<float>(i) * 78.0f;
        w.y = 32.0f;
        w.w = 68.0f;
        w.h = 84.0f;
        w.accentColor = accent;
        w.binding.widgetId = w.id;
        w.binding.targetNodeId = nodeId;
        w.binding.targetParamName = params[i].id ? params[i].id : "";
        w.binding.label = w.label;
        w.binding.minValue = params[i].minValue;
        w.binding.maxValue = params[i].maxValue;
        w.binding.defaultValue = params[i].defaultValue;
        w.binding.dawSlotIndex = dawStartSlot + static_cast<int>(i);
        subDoc.addSceneWidget(std::move(w), false);
    }
}

void wireSynthInsideSubgraph(
    PatchDocument& sub,
    const FactoryModuleSpec& spec,
    const nodes::NodeRegistry& reg)
{
    const uint64_t midiIn = sub.addNode(reg, "sub.in_midi", 40.0f, 120.0f, false);
    const uint64_t outL = sub.addNode(reg, "sub.out_audio", 720.0f, 100.0f, false);
    const uint64_t outR = sub.addNode(reg, "sub.out_audio", 720.0f, 200.0f, false);
    const uint64_t n2c = sub.addNode(reg, "midi.note_to_cv", 160.0f, 120.0f, false);
    const uint64_t adsr = sub.addNode(reg, "mod.adsr", 290.0f, 220.0f, false);
    sub.setNodeParam(adsr, "attackMs", 12.0f, false);
    sub.setNodeParam(adsr, "decayMs", 280.0f, false);
    sub.setNodeParam(adsr, "sustain", 0.65f, false);
    sub.setNodeParam(adsr, "releaseMs", 320.0f, false);
    sub.addCable(core::SignalType::Midi, midiIn, 0, n2c, 0, false);
    sub.addCable(core::SignalType::CV, n2c, 1, adsr, 0, false);

    const std::string pri = reg.contains(spec.primaryNodeTypeId) ? spec.primaryNodeTypeId : "osc.basic";
    const uint64_t priId = sub.addNode(reg, pri, 300.0f, 90.0f, false);
    if (const auto* pm = reg.find(pri)) {
        if (pri.rfind("inst.", 0) == 0) {
            for (uint32_t pi = 0, midIdx = 0; pi < pm->ports.size(); ++pi) {
                if (!pm->ports[pi].isOutput && pm->ports[pi].type == core::SignalType::Midi) {
                    sub.addCable(core::SignalType::Midi, midiIn, 0, priId, midIdx, false);
                    break;
                }
                if (!pm->ports[pi].isOutput) ++midIdx;
            }
        } else {
            sub.addCable(core::SignalType::CV, n2c, 0, priId, 0, false);
        }
    }

    uint64_t stageId = priId;
    if (!spec.secondaryNodeTypeId.empty() && reg.contains(spec.secondaryNodeTypeId)) {
        const uint64_t secId = sub.addNode(reg, spec.secondaryNodeTypeId, 470.0f, 100.0f, false);
        sub.addCable(core::SignalType::Audio, priId, 0, secId, 0, false);
        stageId = secId;
    }

    const uint64_t vca = sub.addNode(reg, "util.gain", 600.0f, 120.0f, false);
    sub.setNodeParam(vca, "gain", 0.72f, false);
    sub.addCable(core::SignalType::Audio, stageId, 0, vca, 0, false);
    sub.addCable(core::SignalType::CV, adsr, 0, vca, 1, false);
    sub.addCable(core::SignalType::Audio, vca, 0, outL, 0, false);
    sub.addCable(core::SignalType::Audio, vca, 0, outR, 0, false);

    if (const auto* n = sub.findNode(priId))
        attachMiniPanelWidgets(sub, priId, spec.name, spec.accentColorArgb, n->processor.get(), 0);
}

void wireSequencerOrCvInsideSubgraph(
    PatchDocument& sub,
    const FactoryModuleSpec& spec,
    const nodes::NodeRegistry& reg,
    bool isCv)
{
    const std::string pri = reg.contains(spec.primaryNodeTypeId) ? spec.primaryNodeTypeId : (isCv ? "mod.lfo_wide" : "midi.turing_machine");
    const uint64_t n1 = sub.addNode(reg, pri, 200.0f, 110.0f, false);
    if (isCv) {
        const uint64_t cvOut = sub.addNode(reg, "sub.out_cv", 620.0f, 110.0f, false);
        sub.addCable(core::SignalType::CV, n1, 0, cvOut, 0, false);
        if (!spec.secondaryNodeTypeId.empty() && reg.contains(spec.secondaryNodeTypeId)) {
            const uint64_t n2 = sub.addNode(reg, spec.secondaryNodeTypeId, 400.0f, 200.0f, false);
            const uint64_t cvOut2 = sub.addNode(reg, "sub.out_cv", 620.0f, 200.0f, false);
            sub.addCable(core::SignalType::CV, n2, 0, cvOut2, 0, false);
        }
    } else {
        const uint64_t clk = sub.addNode(reg, "seq.master_clock", 60.0f, 110.0f, false);
        const uint64_t mOut = sub.addNode(reg, "sub.out_midi", 620.0f, 110.0f, false);
        sub.setNodeParam(clk, "bpmOrRatio", 120.0f, false);
        if (const auto* pm = reg.find(pri)) {
            for (const auto& port : pm->ports) {
                if (!port.isOutput && (port.type == core::SignalType::Data || port.type == core::SignalType::CV)) {
                    sub.addCable(core::SignalType::Data, clk, 0, n1, 0, false);
                    break;
                }
            }
        }
        uint64_t tail = n1;
        if (!spec.secondaryNodeTypeId.empty() && reg.contains(spec.secondaryNodeTypeId)) {
            const uint64_t n2 = sub.addNode(reg, spec.secondaryNodeTypeId, 420.0f, 110.0f, false);
            if (const auto* m1 = reg.find(pri); m1) {
                for (const auto& op : m1->ports) {
                    if (op.isOutput && op.type == core::SignalType::Midi) {
                        sub.addCable(core::SignalType::Midi, n1, 0, n2, 0, false);
                        tail = n2;
                        break;
                    }
                }
            }
        }
        if (const auto* tm = reg.find(spec.secondaryNodeTypeId.empty() ? pri : spec.secondaryNodeTypeId); tm) {
            for (const auto& op : tm->ports) {
                if (op.isOutput && op.type == core::SignalType::Midi) {
                    sub.addCable(core::SignalType::Midi, tail, 0, mOut, 0, false);
                    break;
                }
            }
        }
    }
    if (const auto* n = sub.findNode(n1))
        attachMiniPanelWidgets(sub, n1, spec.name, spec.accentColorArgb, n->processor.get(), 0);
}

void wireStereoFxInsideSubgraph(
    PatchDocument& sub,
    const FactoryModuleSpec& spec,
    const nodes::NodeRegistry& reg)
{
    const uint64_t inL = sub.addNode(reg, "sub.in_audio", 40.0f, 100.0f, false);
    const uint64_t inR = sub.addNode(reg, "sub.in_audio", 40.0f, 190.0f, false);
    const uint64_t outL = sub.addNode(reg, "sub.out_audio", 700.0f, 100.0f, false);
    const uint64_t outR = sub.addNode(reg, "sub.out_audio", 700.0f, 190.0f, false);

    const std::string pri = reg.contains(spec.primaryNodeTypeId) ? spec.primaryNodeTypeId : "fx.chorus";
    const uint64_t n1 = sub.addNode(reg, pri, 250.0f, 120.0f, false);
    const auto* m1 = reg.find(pri);
    uint32_t n1InAud = 0, n1OutAud = 0;
    if (m1) {
        for (const auto& p : m1->ports) {
            if (p.type == core::SignalType::Audio) { if (p.isOutput) ++n1OutAud; else ++n1InAud; }
        }
    }
    if (n1InAud >= 1) sub.addCable(core::SignalType::Audio, inL, 0, n1, 0, false);
    if (n1InAud >= 2) sub.addCable(core::SignalType::Audio, inR, 0, n1, 1, false);

    uint64_t tail = n1;
    uint32_t tailOutAud = n1OutAud;
    if (!spec.secondaryNodeTypeId.empty() && reg.contains(spec.secondaryNodeTypeId)) {
        const uint64_t n2 = sub.addNode(reg, spec.secondaryNodeTypeId, 470.0f, 120.0f, false);
        if (const auto* m2 = reg.find(spec.secondaryNodeTypeId)) {
            uint32_t n2InAud = 0, n2OutAud = 0;
            for (const auto& p : m2->ports) {
                if (p.type == core::SignalType::Audio) { if (p.isOutput) ++n2OutAud; else ++n2InAud; }
            }
            if (n1OutAud >= 1 && n2InAud >= 1) sub.addCable(core::SignalType::Audio, n1, 0, n2, 0, false);
            if (n1OutAud >= 2 && n2InAud >= 2) sub.addCable(core::SignalType::Audio, n1, 1, n2, 1, false);
            if (n2InAud >= 1 && n2OutAud >= 1) {
                tail = n2;
                tailOutAud = n2OutAud;
            }
        }
    }

    if (tailOutAud >= 1) sub.addCable(core::SignalType::Audio, tail, 0, outL, 0, false);
    else sub.addCable(core::SignalType::Audio, inL, 0, outL, 0, false);
    if (tailOutAud >= 2) sub.addCable(core::SignalType::Audio, tail, 1, outR, 0, false);
    else if (tailOutAud == 1) sub.addCable(core::SignalType::Audio, tail, 0, outR, 0, false);
    else sub.addCable(core::SignalType::Audio, inR, 0, outR, 0, false);

    if (const auto* n = sub.findNode(n1))
        attachMiniPanelWidgets(sub, n1, spec.name, spec.accentColorArgb, n->processor.get(), 0);
}

} // namespace

bool buildBespokeFactorySubgraph(
    PatchDocument& sub,
    const FactoryModuleSpec& spec,
    const nodes::NodeRegistry& reg,
    bool isPolyVoice,
    std::string_view primaryType);

PackagedModuleEntry buildFactoryModuleEntryImpl(
    const FactoryModuleSpec& spec,
    const nodes::NodeRegistry& registry)
{
    PatchDocument doc;
    doc.setName(spec.name);

    const std::string pri = registry.contains(spec.primaryNodeTypeId) ? spec.primaryNodeTypeId : std::string("mod.module");
    const bool isPolyVoice = (spec.id == "fac_poly_sub" || spec.id == "fac_dual_supersaw" || spec.id == "fac_wavetable_morph");
    const std::string containerType = isPolyVoice ? "mod.poly_module" : "mod.module";
    const uint64_t modId = doc.addNode(registry, containerType, 180.0f, 140.0f, false);

    if (auto* mn = doc.findNode(modId); mn && mn->subgraph) {
        mn->label = spec.name;
        mn->customAccentColor = spec.accentColorArgb;
        if (isPolyVoice)
            doc.setNodeParam(modId, "voices", 8.0f, false);

        if (!buildBespokeFactorySubgraph(*mn->subgraph, spec, registry, isPolyVoice, pri)) {
            if (isSynthVoicePrimary(pri) && containerType == "mod.module") {
                wireSynthInsideSubgraph(*mn->subgraph, spec, registry);
            } else if (isPolyVoice) {
                const uint64_t pmIn = mn->subgraph->addNode(registry, "poly.midi_in", 40.0f, 100.0f, false);
                const uint64_t pmOut = mn->subgraph->addNode(registry, "poly.audio_out", 700.0f, 100.0f, false);
                const uint64_t n2c = mn->subgraph->addNode(registry, "midi.note_to_cv", 160.0f, 100.0f, false);
                const uint64_t adsr = mn->subgraph->addNode(registry, "mod.adsr", 280.0f, 200.0f, false);
                const uint64_t osc = mn->subgraph->addNode(registry, pri, 280.0f, 90.0f, false);
                const uint64_t flt = mn->subgraph->addNode(registry, spec.secondaryNodeTypeId.empty() ? "flt.moog_ladder_nl" : spec.secondaryNodeTypeId, 440.0f, 100.0f, false);
                const uint64_t vca = mn->subgraph->addNode(registry, "util.gain", 580.0f, 100.0f, false);
                mn->subgraph->setNodeParam(vca, "gain", 0.72f, false);
                mn->subgraph->addCable(core::SignalType::Midi, pmIn, 0, n2c, 0, false);
                mn->subgraph->addCable(core::SignalType::CV, n2c, 1, adsr, 0, false);
                mn->subgraph->addCable(core::SignalType::CV, n2c, 0, osc, 0, false);
                mn->subgraph->addCable(core::SignalType::Audio, osc, 0, flt, 0, false);
                mn->subgraph->addCable(core::SignalType::Audio, flt, 0, vca, 0, false);
                mn->subgraph->addCable(core::SignalType::CV, adsr, 0, vca, 1, false);
                mn->subgraph->addCable(core::SignalType::Audio, vca, 0, pmOut, 0, false);
                mn->subgraph->addCable(core::SignalType::Audio, vca, 0, pmOut, 1, false);
                if (const auto* fn = mn->subgraph->findNode(flt))
                    attachMiniPanelWidgets(*mn->subgraph, flt, spec.name, spec.accentColorArgb, fn->processor.get(), 0);
            } else if (isSequencerOrMidiModule(pri)) {
                wireSequencerOrCvInsideSubgraph(*mn->subgraph, spec, registry, false);
            } else if (isCvModModule(pri)) {
                wireSequencerOrCvInsideSubgraph(*mn->subgraph, spec, registry, true);
            } else {
                wireStereoFxInsideSubgraph(*mn->subgraph, spec, registry);
            }
        }
        PatchDocument::syncMacroGroupPorts(*mn);
    }

    const auto* modNode = doc.findNode(modId);
    ModuleArchiveMetadata meta;
    meta.id = spec.id;
    meta.name = spec.name;
    meta.author = "Plugit Factory";
    meta.version = "6.4.0";
    meta.category = spec.category;
    meta.description = spec.description;
    meta.tags = spec.tags;
    meta.itemKind = spec.isRackReady ? ModuleItemKind::Rack : ModuleItemKind::Module;
    meta.accentColorArgb = spec.accentColorArgb;
    meta.widthHp = spec.widthHp;
    meta.packId = spec.packId;
    meta.previewGlyph = spec.glyphTag;

    if (modNode == nullptr) {
        PackagedModuleEntry fallback;
        fallback.meta = std::move(meta);
        return fallback;
    }

    return ModulePackager::captureNodeAsModule(*modNode, doc, std::move(meta));
}

} // namespace plugit::model
