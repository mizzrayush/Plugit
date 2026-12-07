#include "plugit/editor/LearnTutorialsCatalog.h"
#include "plugit/model/SceneModel.h"
#include <algorithm>
#include <string>

namespace plugit::editor {
namespace {

uint64_t findNextId(const model::SceneModel& sc) noexcept
{
    uint64_t mx = 1;
    for (const auto& w : sc.widgets)
        mx = std::max(mx, w.id + 1);
    return mx;
}

void attachLessonFrontPanel(const LearnLesson& lesson,
                              model::PatchDocument& outDoc,
                              uint64_t focusId,
                              uint64_t scopeId)
{
    auto& sc = outDoc.scene();
    sc.panelTitle = "Plugit Lesson " + std::to_string(lesson.number) + " — " + lesson.title;
    sc.width = 920.0f;
    sc.height = 520.0f;

    uint64_t nextW = findNextId(sc);
    if (const auto* fn = outDoc.findNode(focusId); fn && fn->processor) {
        const auto params = fn->processor->getParameters();
        const size_t maxKnobs = std::min<size_t>(params.size(), 4);
        for (size_t i = 0; i < maxKnobs; ++i) {
            model::SceneWidgetModel kw;
            kw.id = nextW++;
            kw.kind = model::SceneWidgetKind::RotaryKnob;
            kw.label = params[i].displayName;
            kw.tooltip = lesson.title + " — " + std::string(params[i].displayName);
            kw.x = 40.0f + static_cast<float>(i) * 116.0f;
            kw.y = 72.0f;
            kw.w = 96.0f;
            kw.h = 112.0f;
            kw.accentColor = 0xff22d3eeu;
            kw.binding.targetNodeId = focusId;
            kw.binding.targetParamName = params[i].id;
            kw.binding.exposedParamId = params[i].id;
            kw.binding.dawSlotIndex = static_cast<int>(i);
            kw.binding.minValue = params[i].minValue;
            kw.binding.maxValue = params[i].maxValue;
            kw.binding.defaultValue = params[i].defaultValue;
            kw.binding.skew = params[i].skew;
            kw.binding.unit = params[i].unit;
            sc.widgets.push_back(std::move(kw));
        }
    }

    if (lesson.focusNodeTypeId == "mod.rack_canvas") {
        model::SceneWidgetModel rw;
        rw.id = nextW++;
        rw.kind = model::SceneWidgetKind::RackCanvas;
        rw.label = "Modular Eurorack Canvas";
        rw.x = 40.0f;
        rw.y = 204.0f;
        rw.w = 832.0f;
        rw.h = 180.0f;
        rw.rackState.rows = 2;
        rw.rackState.hpPerRow = 64;
        rw.rackState.snapToHp = true;
        rw.rackState.autoPushOverlap = true;
        rw.rackState.cableDroop = 0.42f;
        sc.widgets.push_back(std::move(rw));
    } else if (scopeId != 0) {
        model::SceneWidgetModel sw;
        sw.id = nextW++;
        sw.kind = model::SceneWidgetKind::ScopeDisplay;
        sw.label = "Live Waveform & Peak";
        sw.x = 520.0f;
        sw.y = 72.0f;
        sw.w = 352.0f;
        sw.h = 160.0f;
        sw.scopeNodeId = scopeId;
        sc.widgets.push_back(std::move(sw));
    }

    if (lesson.isInstrument) {
        model::SceneWidgetModel kb;
        kb.id = nextW++;
        kb.kind = model::SceneWidgetKind::Keyboard;
        kb.label = "Audition Keys";
        kb.x = 40.0f;
        kb.y = 396.0f;
        kb.w = 832.0f;
        kb.h = 84.0f;
        sc.widgets.push_back(std::move(kb));
    }
}

void wireAutoSignalChain(model::PatchDocument& outDoc,
                         const nodes::NodeRegistry& registry,
                         uint64_t srcAudioId,
                         uint64_t midiId,
                         uint64_t nodeId,
                         uint64_t outId)
{
    auto* n = outDoc.findNode(nodeId);
    if (!n || !n->processor) return;

    int firstAudIn = -1, firstMidiIn = -1, firstCvIn = -1;
    std::string firstCvInName;
    int firstAudOut = -1, firstMidiOut = -1;
    int inIdx = 0, outIdx = 0;

    for (const auto& p : n->processor->getPorts()) {
        if (!p.isOutput) {
            if (p.type == core::SignalType::Audio && firstAudIn < 0) firstAudIn = inIdx;
            if (p.type == core::SignalType::Midi && firstMidiIn < 0) firstMidiIn = inIdx;
            if (p.type == core::SignalType::CV && firstCvIn < 0) {
                firstCvIn = inIdx;
                if (p.name) firstCvInName = p.name;
            }
            ++inIdx;
        } else {
            if (p.type == core::SignalType::Audio && firstAudOut < 0) firstAudOut = outIdx;
            if (p.type == core::SignalType::Midi && firstMidiOut < 0) firstMidiOut = outIdx;
            ++outIdx;
        }
    }

    if (firstMidiIn >= 0 && midiId != 0)
        outDoc.addCable(core::SignalType::Midi, midiId, 0, nodeId, static_cast<uint32_t>(firstMidiIn), false);
    if (firstAudIn >= 0 && srcAudioId != 0)
        outDoc.addCable(core::SignalType::Audio, srcAudioId, 0, nodeId, static_cast<uint32_t>(firstAudIn), false);

    if (firstCvIn >= 0) {
        std::string lowName = firstCvInName;
        for (char& ch : lowName) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        const bool isPitchOrGate = (lowName.find("pitch") != std::string::npos
                                 || lowName.find("freq") != std::string::npos
                                 || lowName.find("voct") != std::string::npos
                                 || lowName.find("gate") != std::string::npos
                                 || lowName.find("trig") != std::string::npos);
        if (isPitchOrGate && midiId != 0 && registry.contains("midi.note_to_cv")) {
            const uint64_t n2cId = outDoc.addNode(registry, "midi.note_to_cv", 180.0f, 95.0f, false);
            outDoc.addCable(core::SignalType::Midi, midiId, 0, n2cId, 0, false);
            const bool isGate = (lowName.find("gate") != std::string::npos || lowName.find("trig") != std::string::npos);
            outDoc.addCable(core::SignalType::CV, n2cId, isGate ? 1u : 0u, nodeId, static_cast<uint32_t>(firstCvIn), false);
        } else if (registry.contains("mod.lfo")) {
            const uint64_t lfoId = outDoc.addNode(registry, "mod.lfo", 260.0f, 340.0f, false);
            outDoc.setNodeParam(lfoId, "rateHz", 1.8f, false);
            outDoc.setNodeParam(lfoId, "depth", 0.55f, false);
            outDoc.addCable(core::SignalType::CV, lfoId, 0, nodeId, static_cast<uint32_t>(firstCvIn), false);
        }
    }

    if (firstAudOut >= 0 && outId != 0) {
        outDoc.addCable(core::SignalType::Audio, nodeId, static_cast<uint32_t>(firstAudOut), outId, 0, false);
        outDoc.addCable(core::SignalType::Audio, nodeId, static_cast<uint32_t>(firstAudOut), outId, 1, false);
    } else if (srcAudioId != 0 && outId != 0) {
        outDoc.addCable(core::SignalType::Audio, srcAudioId, 0, outId, 0, false);
        outDoc.addCable(core::SignalType::Audio, srcAudioId, 0, outId, 1, false);
    }
    (void)firstMidiOut;
}

} // namespace

bool buildRichTrackLessonPatch(const LearnLesson& lesson,
                               model::PatchDocument& outDoc,
                               const nodes::NodeRegistry& registry)
{
    if (!registry.contains(lesson.focusNodeTypeId))
        return false;

    outDoc.clear(false);
    outDoc.setName(lesson.title);
    outDoc.exportConfig().pluginName = lesson.title;
    outDoc.exportConfig().isSynth = lesson.isInstrument;

    const uint64_t midiId = outDoc.addNode(registry, "core.midi_in", 40.0f, 150.0f, false);
    const uint64_t outId = outDoc.addNode(registry, "core.audio_out", 880.0f, 190.0f, false);
    const uint64_t scopeId = registry.contains("util.scope_tap")
        ? outDoc.addNode(registry, "util.scope_tap", 740.0f, 340.0f, false)
        : 0;

    uint64_t focusId = 0;

    if (lesson.usePolyModule && registry.contains("mod.poly_module")) {
        const uint64_t polyId = outDoc.addNode(registry, "mod.poly_module", 280.0f, 140.0f, false);
        outDoc.addCable(core::SignalType::Midi, midiId, 0, polyId, 0, false);
        if (auto* poly = outDoc.findNode(polyId)) {
            poly->params["voices"] = 16.0f;
            poly->params["oversample"] = 1.0f;
            if (poly->subgraph && registry.contains("poly.voice_info")
                && registry.contains("osc.basic") && registry.contains("mod.adsr")
                && registry.contains("util.gain") && registry.contains("poly.audio_out"))
            {
                poly->subgraph->clear(false);
                const uint64_t vInfo = poly->subgraph->addNode(registry, "poly.voice_info", 40.0f, 120.0f, false);
                const uint64_t osc = poly->subgraph->addNode(registry, "osc.basic", 260.0f, 80.0f, false);
                const uint64_t env = poly->subgraph->addNode(registry, "mod.adsr", 260.0f, 240.0f, false);
                const uint64_t vca = poly->subgraph->addNode(registry, "util.gain", 480.0f, 140.0f, false);
                const uint64_t pOut = poly->subgraph->addNode(registry, "poly.audio_out", 700.0f, 140.0f, false);
                poly->subgraph->setNodeParam(vca, "gain", 0.0f, false);
                poly->subgraph->addCable(core::SignalType::CV, vInfo, 0, osc, 0, false);
                poly->subgraph->addCable(core::SignalType::CV, vInfo, 2, env, 0, false);
                poly->subgraph->addCable(core::SignalType::Audio, osc, 0, vca, 0, false);
                poly->subgraph->addCable(core::SignalType::CV, env, 0, vca, 1, false);
                poly->subgraph->addCable(core::SignalType::Audio, vca, 0, pOut, 0, false);
                poly->subgraph->addCable(core::SignalType::Audio, vca, 0, pOut, 1, false);
            }
        }
        focusId = outDoc.addNode(registry, lesson.focusNodeTypeId, 520.0f, 160.0f, false);
        wireAutoSignalChain(outDoc, registry, polyId, midiId, focusId, outId);
    } else if (lesson.useParallelModule && registry.contains("mod.parallel_module")) {
        const uint64_t oscId = outDoc.addNode(registry, "osc.basic", 140.0f, 220.0f, false);
        const uint64_t parId = outDoc.addNode(registry, "mod.parallel_module", 330.0f, 160.0f, false);
        if (auto* par = outDoc.findNode(parId)) {
            par->params["copies"] = 6.0f;
            if (par->subgraph && registry.contains("core.audio_in")
                && registry.contains("flt.svf") && registry.contains("core.audio_out"))
            {
                par->subgraph->clear(false);
                const uint64_t sIn = par->subgraph->addNode(registry, "core.audio_in", 40.0f, 120.0f, false);
                const uint64_t sFlt = par->subgraph->addNode(registry, "flt.svf", 260.0f, 120.0f, false);
                const uint64_t sOut = par->subgraph->addNode(registry, "core.audio_out", 480.0f, 120.0f, false);
                par->subgraph->setNodeParam(sFlt, "cutoffHz", 1600.0f, false);
                par->subgraph->addCable(core::SignalType::Audio, sIn, 0, sFlt, 0, false);
                par->subgraph->addCable(core::SignalType::Audio, sFlt, 0, sOut, 0, false);
                par->subgraph->addCable(core::SignalType::Audio, sFlt, 0, sOut, 1, false);
            }
        }
        outDoc.addCable(core::SignalType::Audio, oscId, 0, parId, 1, false);
        outDoc.addCable(core::SignalType::Audio, oscId, 0, parId, 2, false);
        focusId = outDoc.addNode(registry, lesson.focusNodeTypeId, 560.0f, 180.0f, false);
        wireAutoSignalChain(outDoc, registry, parId, midiId, focusId, outId);
    } else if (lesson.track.find("Dynamics") != std::string::npos && registry.contains("osc.supersaw")) {
        // Track 6 Dynamics / Mastering: Supersaw + Safety Limiter reference chain
        const uint64_t srcId = outDoc.addNode(registry, "osc.supersaw", 160.0f, 220.0f, false);
        focusId = outDoc.addNode(registry, lesson.focusNodeTypeId, 460.0f, 190.0f, false);
        wireAutoSignalChain(outDoc, registry, srcId, midiId, focusId, outId);
    } else {
        const uint64_t srcId = lesson.isInstrument
            ? outDoc.addNode(registry, "osc.basic", 180.0f, 230.0f, false)
            : outDoc.addNode(registry, "core.audio_in", 180.0f, 230.0f, false);
        focusId = outDoc.addNode(registry, lesson.focusNodeTypeId, 460.0f, 190.0f, false);
        wireAutoSignalChain(outDoc, registry, srcId, midiId, focusId, outId);
    }

    if (scopeId != 0 && focusId != 0) {
        int scopeSrcPort = -1;
        if (const auto* fn = outDoc.findNode(focusId); fn && fn->processor) {
            int oi = 0;
            for (const auto& pd : fn->processor->getPorts()) {
                if (pd.isOutput) {
                    if (pd.type == core::SignalType::Audio) { scopeSrcPort = oi; break; }
                    ++oi;
                }
            }
        }
        if (scopeSrcPort >= 0) {
            outDoc.addCable(core::SignalType::Audio, focusId, static_cast<uint32_t>(scopeSrcPort), scopeId, 0, false);
        } else {
            for (const auto& c : outDoc.cables()) {
                if (c.dstNodeId == outId && c.dstPort == 0 && c.signalType == core::SignalType::Audio) {
                    outDoc.addCable(core::SignalType::Audio, c.srcNodeId, c.srcPort, scopeId, 0, false);
                    break;
                }
            }
        }
    }

    // Wireless Bus companion showcase for Track 5 Buses / Subgraphs
    if ((lesson.track.find("Bus") != std::string::npos || lesson.track.find("Subgraph") != std::string::npos)
        && registry.contains("bus.send_audio") && registry.contains("bus.recv_audio")) {
        const uint64_t sendId = outDoc.addNode(registry, "bus.send_audio", 480.0f, 360.0f, false);
        const uint64_t recvId = outDoc.addNode(registry, "bus.recv_audio", 680.0f, 360.0f, false);
        outDoc.addCable(core::SignalType::Audio, sendId, 0, recvId, 0, false);
    } else if (!lesson.companionNodeTypeId.empty()
               && lesson.companionNodeTypeId != lesson.focusNodeTypeId
               && registry.contains(lesson.companionNodeTypeId)) {
        outDoc.addNode(registry, lesson.companionNodeTypeId, 520.0f, 360.0f, false);
    }

    model::GraphGroupFrame frame;
    frame.title = "Lesson " + std::to_string(lesson.number) + " [" + lesson.track + "] " + lesson.title;
    frame.comment = lesson.summary;
    frame.x = 20.0f;
    frame.y = 70.0f;
    frame.w = 960.0f;
    frame.h = 420.0f;
    frame.accentColor = lesson.isInstrument ? 0xff22d3eeu : 0xfff59e0bu;
    outDoc.addGroupFrame(std::move(frame), false);

    attachLessonFrontPanel(lesson, outDoc, focusId, scopeId);
    return true;
}

} // namespace plugit::editor
