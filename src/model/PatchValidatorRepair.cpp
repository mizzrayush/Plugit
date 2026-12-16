#include "plugit/model/PatchValidator.h"
#include "PatchBuilderHelper.h"
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

namespace plugit::model {

namespace {

bool isClockType(std::string_view t) noexcept
{
    return t.rfind("seq.", 0) == 0 || t == "data.metro" || t == "data.euclidean" || t == "sys.impulse_gen";
}

bool repairPass(PatchDocument& doc,
                const nodes::NodeRegistry& registry,
                std::vector<PatchDiagnosticItem>& log,
                bool isRootDoc = true)
{
    bool mutated = false;

    // 1. Remap unknown node typeIds -> valid closest types or remove broken unrecoverable stubs
    std::vector<uint64_t> nodeIds;
    nodeIds.reserve(doc.nodes().size());
    for (const auto& n : doc.nodes())
        nodeIds.push_back(n.id);

    for (const uint64_t nid : nodeIds) {
        auto* nm = doc.findNode(nid);
        if (!nm)
            continue;
        if (!registry.find(nm->typeId)) {
            const std::string resolved = PatchValidator::resolveBestTypeId(nm->typeId, registry);
            if (!resolved.empty()) {
                const std::string oldType = nm->typeId;
                doc.swapNodePreserveCables(nid, registry, resolved, false);
                log.push_back({ValidationSeverity::Info, "UNKNOWN_TYPEID", nid, 0, 0, nm->label,
                               "Remapped '" + oldType + "' -> '" + resolved + "'.", true});
                mutated = true;
            }
        }
    }

    // 2. Clamp parameter values + fix stopped clocks + cure unclosed VCA + widen ultra-narrow clock pulses
    for (const auto& n : doc.nodes()) {
        const auto* meta = registry.find(n.typeId);
        if (!meta)
            continue;
        for (const auto& pd : meta->parameters) {
            if (const auto it = n.params.find(pd.id); it != n.params.end()) {
                if (!std::isfinite(it->second) || it->second < pd.minValue || it->second > pd.maxValue) {
                    const float clamped = std::isfinite(it->second)
                        ? std::clamp(it->second, pd.minValue, pd.maxValue)
                        : pd.defaultValue;
                    doc.setNodeParam(n.id, pd.id, clamped, false);
                    log.push_back({ValidationSeverity::Info, "PARAM_OUT_OF_RANGE", n.id, 0, 0, n.label,
                                   "Clamped parameter '" + std::string(pd.id) + "'.", true});
                    mutated = true;
                }
            }
        }
        if (isClockType(n.typeId)) {
            if (const auto r = n.params.find("run"); r != n.params.end() && r->second < 0.5f) {
                doc.setNodeParam(n.id, "run", 1.0f, false);
                log.push_back({ValidationSeverity::Info, "STOPPED_CLOCK", n.id, 0, 0, n.label,
                               "Enabled stopped clock/sequencer run=1.", true});
                mutated = true;
            }
            if (const auto en = n.params.find("enabled"); en != n.params.end() && en->second < 0.5f) {
                doc.setNodeParam(n.id, "enabled", 1.0f, false);
                log.push_back({ValidationSeverity::Info, "STOPPED_CLOCK", n.id, 0, 0, n.label,
                               "Enabled disabled clock/metro enabled=1.", true});
                mutated = true;
            }
            if (const auto rh = n.params.find("rateHz"); rh != n.params.end() && rh->second <= 0.01f) {
                doc.setNodeParam(n.id, "rateHz", 2.0f, false);
                log.push_back({ValidationSeverity::Info, "STOPPED_CLOCK", n.id, 0, 0, n.label,
                               "Restored zero rateHz clock to 2.0 Hz.", true});
                mutated = true;
            }
            if (const auto bpm = n.params.find("bpmOrRatio"); bpm != n.params.end()
                && (bpm->second <= 0.01f || (n.typeId == "seq.master_clock" && bpm->second < 5.0f))) {
                doc.setNodeParam(n.id, "bpmOrRatio", 120.0f, false);
                log.push_back({ValidationSeverity::Info, "STOPPED_CLOCK", n.id, 0, 0, n.label,
                               "Restored stalled clock bpmOrRatio to 120 BPM.", true});
                mutated = true;
            }
            if (const auto pw = n.params.find("pulseWidth"); pw != n.params.end() && pw->second < 0.02f) {
                doc.setNodeParam(n.id, "pulseWidth", 0.25f, false);
                log.push_back({ValidationSeverity::Info, "MISSED_CLOCK_PULSE", n.id, 0, 0, n.label,
                               "Widened narrow clock pulseWidth to 0.25 to prevent missed triggers.", true});
                mutated = true;
            }
        }
        if (n.typeId == "util.gain") {
            const float g = n.params.contains("gain") ? n.params.at("gain") : 1.0f;
            bool hasCvGainIn = false;
            for (const auto& c : doc.cables()) {
                if (c.dstNodeId == n.id && c.dstPort == 1 && c.signalType == core::SignalType::CV)
                    hasCvGainIn = true;
            }
            uint64_t firstAdsrId = 0;
            for (const auto& other : doc.nodes()) {
                if (other.typeId.rfind("mod.adsr", 0) == 0 || other.typeId == "mod.ahd_env"
                    || other.typeId == "mod.trig_env" || other.typeId == "mod.ar") {
                    firstAdsrId = other.id;
                    break;
                }
            }
            if (firstAdsrId != 0 && g >= 0.25f) {
                doc.setNodeParam(n.id, "gain", 0.0f, false);
                if (!hasCvGainIn)
                    detail::connectNodes(doc, registry, firstAdsrId, "envOut", core::SignalType::CV, n.id, "modCv");
                log.push_back({ValidationSeverity::Info, "UNCLOSED_ENV", n.id, 0, 0, n.label,
                               hasCvGainIn ? "Zeroed VCA baseline gain to eliminate envelope bleed."
                                           : "Wired envelope to VCA modCv and zeroed baseline gain.",
                               true});
                mutated = true;
            }
        }
    }

    // 2b. Ensure seq.step_seq* have clockIn driven so sequencers advance reliably
    for (const auto& n : doc.nodes()) {
        if (n.typeId.rfind("seq.step_seq", 0) != 0)
            continue;
        const auto* meta = registry.find(n.typeId);
        if (!meta)
            continue;
        uint32_t inIdx = 0;
        bool hasClockPort = false;
        for (const auto& p : meta->ports) {
            if (p.isOutput) continue;
            if (std::string_view(p.name) == "clockIn" || std::string_view(p.name) == "clock" || std::string_view(p.name) == "clk") {
                hasClockPort = true;
                break;
            }
            ++inIdx;
        }
        if (!hasClockPort)
            continue;
        bool wired = false;
        for (const auto& c : doc.cables()) {
            if (c.dstNodeId == n.id && c.dstPort == inIdx) {
                wired = true;
                break;
            }
        }
        if (!wired) {
            uint64_t clkId = 0;
            for (const auto& cand : doc.nodes()) {
                if (cand.typeId == "seq.master_clock") {
                    clkId = cand.id;
                    break;
                }
            }
            if (clkId == 0) {
                clkId = doc.addNode(registry, "seq.master_clock", n.x - 190.0f, n.y, false);
                if (clkId != 0) {
                    doc.setNodeParam(clkId, "bpmOrRatio", 120.0f, false);
                    doc.setNodeParam(clkId, "run", 1.0f, false);
                }
            }
            if (clkId != 0 && detail::connectNodes(doc, registry, clkId, "", core::SignalType::CV, n.id, "clockIn")) {
                log.push_back({ValidationSeverity::Info, "STOPPED_CLOCK", n.id, 0, 0, n.label,
                               "Wired seq.master_clock to step sequencer clockIn.", true});
                mutated = true;
            }
        }
    }

    // 3. Remove dangling or invalid cables & coerce clock Data->CV triggers cleanly
    std::vector<uint64_t> badCableIds;
    struct ClockDataFix { uint64_t cableId; uint64_t srcId; uint64_t dstId; std::string dstPort; float x; float y; };
    std::vector<ClockDataFix> clockFixes;
    struct VcaCvRewire { uint64_t cableId; uint64_t srcId; uint64_t dstId; };
    std::vector<VcaCvRewire> vcaCvFixes;

    for (const auto& c : doc.cables()) {
        const auto* src = doc.findNode(c.srcNodeId);
        const auto* dst = doc.findNode(c.dstNodeId);
        if (!src || !dst) {
            badCableIds.push_back(c.id);
            continue;
        }
        const auto* sm = registry.find(src->typeId);
        const auto* dm = registry.find(dst->typeId);
        uint32_t srcOutCount = 0;
        if (sm) {
            for (const auto& p : sm->ports)
                if (p.isOutput) ++srcOutCount;
        }
        uint32_t dstInCount = 0;
        core::SignalType dstSig = c.signalType;
        std::string dstPortId;
        if (dm) {
            for (const auto& p : dm->ports) {
                if (p.isOutput) continue;
                if (dstInCount == c.dstPort) { dstSig = p.type; dstPortId = std::string(p.name); }
                ++dstInCount;
            }
        }
        if ((sm && c.srcPort >= srcOutCount) || (dm && c.dstPort >= dstInCount)) {
            badCableIds.push_back(c.id);
            continue;
        }
        if (dst->typeId == "util.gain" && c.dstPort == 0 && c.signalType == core::SignalType::CV) {
            vcaCvFixes.push_back({c.id, src->id, dst->id});
            continue;
        }
        const bool isCvEnvTarget = (dstSig == core::SignalType::CV || dst->typeId == "mod.adsr"
            || dst->typeId == "mod.ahd_env" || dst->typeId == "mod.trig_env"
            || dst->typeId == "mod.ar" || dst->typeId == "util.gain");
        if (isClockType(src->typeId) && c.signalType == core::SignalType::Data && isCvEnvTarget) {
            clockFixes.push_back({c.id, src->id, dst->id, dstPortId, (src->x + dst->x) * 0.5f, (src->y + dst->y) * 0.5f});
        }
    }
    for (const uint64_t cid : badCableIds) {
        doc.removeCable(cid, false);
        log.push_back({ValidationSeverity::Info, "DANGLING_CABLE", 0, cid, 0, {}, "Removed invalid or out-of-range cable.", true});
        mutated = true;
    }
    for (const auto& vf : vcaCvFixes) {
        doc.removeCable(vf.cableId, false);
        if (detail::connectNodes(doc, registry, vf.srcId, "", core::SignalType::CV, vf.dstId, "modCv")) {
            log.push_back({ValidationSeverity::Info, "UNCLOSED_ENV", vf.dstId, vf.cableId, 0, "VCA",
                           "Moved CV envelope cable from util.gain audio input (port 0) to modCv (port 1).", true});
            mutated = true;
        }
    }
    for (const auto& fx : clockFixes) {
        doc.removeCable(fx.cableId, false);
        const uint64_t convId = doc.addNode(registry, "conv.data_to_cv", fx.x, fx.y, false);
        if (convId != 0) {
            detail::connectNodes(doc, registry, fx.srcId, "", core::SignalType::Data, convId, "");
            detail::connectNodes(doc, registry, convId, "", core::SignalType::CV, fx.dstId, fx.dstPort);
            log.push_back({ValidationSeverity::Info, "MISSED_CLOCK_PULSE", fx.dstId, fx.cableId, 0, {},
                           "Inserted conv.data_to_cv trigger bridge for sub-block safe clock gating.", true});
            mutated = true;
        }
    }

    // 4. Heal disconnected root core.audio_out or subgraph poly.audio_out
    {
    const std::string_view outTargetType = isRootDoc ? "core.audio_out" : "poly.audio_out";
    uint64_t outId = 0;
    for (const auto& n : doc.nodes()) {
        if (n.typeId == outTargetType) {
            outId = n.id;
            break;
        }
    }
    if (isRootDoc && outId == 0 && !doc.nodes().empty()) {
        float mx = 0.0f, my = 0.0f;
        detail::computeMaxNodeExtents(doc, mx, my);
        outId = doc.addNode(registry, "core.audio_out", mx, 140.0f, false);
        mutated = (outId != 0);
    }
    if (outId != 0) {
        bool outConnected = false;
        for (const auto& c : doc.cables()) {
            if (c.dstNodeId == outId && c.signalType == core::SignalType::Audio) {
                outConnected = true;
                break;
            }
        }
        if (!outConnected) {
            // Find last audio-producing node with no downstream audio connections
            std::unordered_set<uint64_t> hasAudioOutWire;
            for (const auto& c : doc.cables()) {
                if (c.signalType == core::SignalType::Audio)
                    hasAudioOutWire.insert(c.srcNodeId);
            }
            uint64_t bestSrc = 0;
            for (auto it = doc.nodes().rbegin(); it != doc.nodes().rend(); ++it) {
                if (it->id == outId || it->typeId == outTargetType)
                    continue;
                if (detail::countPortsBySignal(registry, it->typeId, core::SignalType::Audio, true) > 0) {
                    if (!hasAudioOutWire.contains(it->id)) {
                        bestSrc = it->id;
                        break;
                    }
                    if (bestSrc == 0)
                        bestSrc = it->id;
                }
            }
            if (bestSrc != 0) {
                detail::connectAudioPair(doc, registry, bestSrc, outId);
                log.push_back({ValidationSeverity::Info, "DISCONNECTED_AUDIO_OUT", outId, 0, 0,
                               isRootDoc ? "Audio Out" : "Voice Out",
                               "Connected active audio chain output to Audio Out.", true});
                mutated = true;
            }
        }
    }
    }

    // 5. Connect orphaned Scene3D nodes / disconnected sub-chains to scene3d.view if present
    std::vector<uint64_t> viewIds;
    for (const auto& n : doc.nodes()) {
        if (n.typeId == "scene3d.view" || n.typeId == "scene3d.world")
            viewIds.push_back(n.id);
    }
    if (!viewIds.empty()) {
        std::unordered_map<uint64_t, std::vector<uint64_t>> revAdj;
        std::unordered_set<uint64_t> hasOutgoing;
        for (const auto& c : doc.cables()) {
            revAdj[c.dstNodeId].push_back(c.srcNodeId);
            hasOutgoing.insert(c.srcNodeId);
        }
        std::unordered_set<uint64_t> reachable;
        std::vector<uint64_t> q = viewIds;
        for (uint64_t vid : viewIds)
            reachable.insert(vid);
        for (size_t i = 0; i < q.size(); ++i) {
            if (const auto it = revAdj.find(q[i]); it != revAdj.end()) {
                for (uint64_t s : it->second) {
                    if (reachable.insert(s).second)
                        q.push_back(s);
                }
            }
        }
        for (const auto& n : doc.nodes()) {
            if (n.typeId.rfind("scene3d.", 0) != 0 || n.typeId == "scene3d.view"
                || n.typeId == "scene3d.world" || n.typeId == "scene3d.listener")
                continue;
            if (!reachable.contains(n.id) && !hasOutgoing.contains(n.id)) {
                if (detail::connectNodes(doc, registry, n.id, "", core::SignalType::SceneObject, viewIds.front(), "")) {
                    log.push_back({ValidationSeverity::Info, "ORPHAN_3D_OBJECT", n.id, 0, 0, n.label,
                                   "Attached unreachable Scene3D node/chain to scene3d.view/world.", true});
                    mutated = true;
                }
            }
        }
    }

    // 6. Recurse into nested subgraphs (subgraphs are not root audio outputs)
    for (const auto& n : doc.nodes()) {
        if (n.subgraph) {
            if (repairPass(*n.subgraph, registry, log, false))
                mutated = true;
        }
    }

    return mutated;
}

} // namespace

PatchValidationReport PatchValidator::validateAndRepair(
    PatchDocument& doc,
    const nodes::NodeRegistry& registry,
    bool allowAutoRepair,
    uint32_t maxPasses)
{
    std::vector<PatchDiagnosticItem> fixLog;
    if (allowAutoRepair) {
        for (uint32_t pass = 0; pass < std::max(1u, maxPasses); ++pass) {
            bool changed = repairPass(doc, registry, fixLog);
            if (detail::runDeepRepairRules(doc, registry, fixLog))
                changed = true;
            if (!changed)
                break;
        }
    }

    PatchValidationReport rep = inspectOnly(doc, registry);
    rep.sanity = runAudioSanityCheck(doc, registry);

    // If audio is hot (> 4.0) after repair, attenuate core.audio_out gain automatically
    if (allowAutoRepair && rep.sanity.compiledOk && !rep.sanity.withinBounds && rep.sanity.peakAmplitude > 4.0f) {
        for (const auto& n : doc.nodes()) {
            if (n.typeId == "core.audio_out") {
                const float g = n.params.contains("gain") ? n.params.at("gain") : 1.0f;
                const float safeGain = std::clamp(g * (1.8f / std::max(1.0f, rep.sanity.peakAmplitude)), 0.05f, 1.0f);
                doc.setNodeParam(n.id, "gain", safeGain, false);
                fixLog.push_back({ValidationSeverity::Info, "HOT_OUTPUT_TRIM", n.id, 0, 0, n.label,
                               "Attenuated hot master gain into bounded range.", true});
                rep.sanity = runAudioSanityCheck(doc, registry);
                break;
            }
        }
    }

    for (auto& fix : fixLog) {
        ++rep.autoFixedCount;
        rep.diagnostics.push_back(std::move(fix));
    }

    uint64_t rootOutId = 0;
    for (const auto& n : doc.nodes()) {
        if (n.typeId == "core.audio_out") {
            rootOutId = n.id;
            break;
        }
    }
    if (rootOutId != 0 && (!rep.sanity.compiledOk || !rep.sanity.nonSilent)) {
        if (rep.sanity.compiledOk && !rep.sanity.nonSilent) {
            rep.diagnostics.push_back({ValidationSeverity::Warning, "SILENT_AUDIO_OUTPUT", rootOutId, 0, 0, "Audio Out",
                                       "Root patch with core.audio_out produced silence during sanity render.", false});
            ++rep.warningCount;
        }
    }
    rep.valid = (rep.errorCount == 0) && rep.sanity.compiledOk && rep.sanity.finiteOutput
        && rep.sanity.withinBounds && (rootOutId == 0 || rep.sanity.nonSilent);
    return rep;
}

} // namespace plugit::model
