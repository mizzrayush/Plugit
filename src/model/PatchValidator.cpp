#include "plugit/model/PatchValidator.h"
#include "plugit/core/scene/GlslShaderTranspiler.h"
#include "plugit/core/scene/MultipassShaderParser.h"
#include "plugit/core/scene/SceneScriptEngine.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace plugit::model {

namespace {

std::string lowerStr(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (char c : s)
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

void checkQuickJsSyntax(const std::string& source, std::string& outErr, uint32_t& outLine)
{
    core::scene::SceneScriptEngine::validateScriptSyntax(source, outErr, outLine);
}

bool isClockOrSeqType(std::string_view t) noexcept
{
    return t.rfind("seq.", 0) == 0 || t == "data.metro" || t == "data.euclidean" || t == "sys.impulse_gen";
}

std::string extractNodeCode(const NodeModel& nm)
{
    if (nm.state.is_object()) {
        if (nm.state.contains("source") && nm.state["source"].is_string()) {
            const auto s = nm.state["source"].get<std::string>();
            if (!s.empty())
                return s;
        }
        if (nm.state.contains("code") && nm.state["code"].is_string()) {
            const auto s = nm.state["code"].get<std::string>();
            if (!s.empty())
                return s;
        }
    }
    if (nm.processor)
        return std::string(nm.processor->getProgramSource());
    return {};
}

void validateGlslSource(
    const std::string& code,
    uint64_t nodeId,
    const std::string& label,
    std::vector<PatchDiagnosticItem>& out)
{
    if (code.empty())
        return;
    const auto parsed = core::scene::MultipassShaderParser::parse(code);
    if (!parsed.valid) {
        out.push_back({ValidationSeverity::Error, "GLSL_SYNTAX", nodeId, 0, parsed.errorLine1Based,
                       label, parsed.errorMessage, false});
        return;
    }
    const auto transpiled = core::scene::GlslShaderTranspiler::transpile(code);
    if (!transpiled.valid) {
        uint32_t line1 = 1;
        std::string msg = "GLSL shader transpilation failed.";
        for (const auto& d : transpiled.diagnostics) {
            if (d.isError) {
                line1 = std::max(1u, d.line1Based);
                msg = d.stage + ": " + d.message;
                break;
            }
        }
        out.push_back({ValidationSeverity::Error, "GLSL_SYNTAX", nodeId, 0, line1, label, msg, false});
    }
}

void validateDocTree(
    const PatchDocument& doc,
    const nodes::NodeRegistry& registry,
    std::vector<PatchDiagnosticItem>& out)
{
    std::unordered_map<uint64_t, const NodeModel*> nodeById;
    for (const auto& nm : doc.nodes())
        nodeById[nm.id] = &nm;

    std::vector<uint64_t> view3dIds;
    std::vector<const NodeModel*> scene3DNodes;
    std::vector<const NodeModel*> audioOutNodes;

    for (const auto& nm : doc.nodes()) {
        const auto* meta = registry.find(nm.typeId);
        if (!meta) {
            out.push_back({ValidationSeverity::Error, "UNKNOWN_TYPEID", nm.id, 0, 0, nm.label,
                           "Unknown node typeId '" + nm.typeId + "'.", false});
            continue;
        }
        if (nm.typeId == "scene3d.view" || nm.typeId == "scene3d.world")
            view3dIds.push_back(nm.id);
        else if (nm.typeId.rfind("scene3d.", 0) == 0)
            scene3DNodes.push_back(&nm);
        if (nm.typeId == "core.audio_out")
            audioOutNodes.push_back(&nm);

        // Parameter range check
        for (const auto& pd : meta->parameters) {
            if (const auto it = nm.params.find(pd.id); it != nm.params.end()) {
                if (!std::isfinite(it->second) || it->second < pd.minValue - 1.0e-4f || it->second > pd.maxValue + 1.0e-4f) {
                    out.push_back({ValidationSeverity::Warning, "PARAM_OUT_OF_RANGE", nm.id, 0, 0, nm.label,
                                   "Parameter '" + std::string(pd.id) + "' value " + std::to_string(it->second)
                                       + " outside [" + std::to_string(pd.minValue) + ", " + std::to_string(pd.maxValue) + "].", false});
                }
            }
        }

        // Stopped clock/sequencer detector (run, enabled, rateHz, bpmOrRatio, unwired step_seq clockIn)
        if (isClockOrSeqType(nm.typeId)) {
            if (const auto it = nm.params.find("run"); it != nm.params.end() && it->second < 0.5f) {
                out.push_back({ValidationSeverity::Warning, "STOPPED_CLOCK", nm.id, 0, 0, nm.label,
                               "Clock/Sequencer '" + nm.label + "' has run=Off; sequence will not emit triggers.", false});
            }
            if (const auto it = nm.params.find("enabled"); it != nm.params.end() && it->second < 0.5f) {
                out.push_back({ValidationSeverity::Warning, "STOPPED_CLOCK", nm.id, 0, 0, nm.label,
                               "Clock/Sequencer '" + nm.label + "' has enabled=Off.", false});
            }
            if (const auto it = nm.params.find("rateHz"); it != nm.params.end() && it->second <= 0.01f) {
                out.push_back({ValidationSeverity::Warning, "STOPPED_CLOCK", nm.id, 0, 0, nm.label,
                               "Clock '" + nm.label + "' rateHz <= 0.01 Hz.", false});
            }
            if (const auto it = nm.params.find("bpmOrRatio"); it != nm.params.end()
                && (it->second <= 0.01f || (nm.typeId == "seq.master_clock" && it->second < 5.0f))) {
                out.push_back({ValidationSeverity::Warning, "STOPPED_CLOCK", nm.id, 0, 0, nm.label,
                               "Master clock '" + nm.label + "' bpmOrRatio too low (< 5 BPM).", false});
            }
            if (nm.typeId.rfind("seq.step_seq", 0) == 0) {
                uint32_t inIdx = 0;
                for (const auto& p : meta->ports) {
                    if (p.isOutput) continue;
                    if (std::string_view(p.name) == "clockIn" || std::string_view(p.name) == "clock" || std::string_view(p.name) == "clk") {
                        bool wired = false;
                        for (const auto& c : doc.cables()) {
                            if (c.dstNodeId == nm.id && c.dstPort == inIdx) {
                                wired = true;
                                break;
                            }
                        }
                        if (!wired) {
                            out.push_back({ValidationSeverity::Warning, "STOPPED_CLOCK", nm.id, 0, 0, nm.label,
                                           "Step sequencer '" + nm.label + "' clockIn is unwired.", false});
                        }
                        break;
                    }
                    ++inIdx;
                }
            }
        }

        // Unclosed envelope heuristic (baseline gain >= 0.25 bleeds even if modCv is connected)
        if (nm.typeId == "util.gain") {
            const float g = nm.params.contains("gain") ? nm.params.at("gain") : 1.0f;
            bool hasCvGainIn = false;
            for (const auto& c : doc.cables()) {
                if (c.dstNodeId == nm.id && c.signalType == core::SignalType::CV)
                    hasCvGainIn = true;
            }
            bool hasEnvUpstream = false;
            for (const auto& other : doc.nodes()) {
                if (other.typeId.rfind("mod.adsr", 0) == 0 || other.typeId == "mod.ahd_env"
                    || other.typeId == "mod.trig_env" || other.typeId == "mod.ar")
                    hasEnvUpstream = true;
            }
            if (hasEnvUpstream && g >= 0.25f) {
                out.push_back({ValidationSeverity::Warning, "UNCLOSED_ENV", nm.id, 0, 0, nm.label,
                               hasCvGainIn ? "VCA 'util.gain' has static gain >= 0.25 alongside connected modCv (sustained bleed risk)."
                                           : "VCA 'util.gain' has static gain >= 0.25 with unwired CV envelope input (sustained bleed risk).",
                               false});
            }
        }

        // QuickJS syntax validation on scene.script / logic.script / sys.script
        if (nm.typeId == "scene.script" || nm.typeId == "logic.script" || nm.typeId == "sys.script") {
            const std::string code = extractNodeCode(nm);
            if (!code.empty()) {
                std::string jsErr;
                uint32_t jsLine = 0;
                checkQuickJsSyntax(code, jsErr, jsLine);
                if (!jsErr.empty())
                    out.push_back({ValidationSeverity::Error, "JS_SYNTAX", nm.id, 0, jsLine, nm.label, jsErr, false});
            }
        }

        // GLSL Shader syntax + transpiler validation on scene.shader_code
        if (nm.typeId == "scene.shader_code")
            validateGlslSource(extractNodeCode(nm), nm.id, nm.label, out);

        if (nm.subgraph)
            validateDocTree(*nm.subgraph, registry, out);
    }

    // Cable & missed-clock-pulse structural checks
    for (const auto& c : doc.cables()) {
        const auto sIt = nodeById.find(c.srcNodeId);
        const auto dIt = nodeById.find(c.dstNodeId);
        if (sIt == nodeById.end() || dIt == nodeById.end()) {
            out.push_back({ValidationSeverity::Error, "DANGLING_CABLE", 0, c.id, 0, {},
                           "Cable references nonexistent source or destination node.", false});
            continue;
        }
        const auto* sm = registry.find(sIt->second->typeId);
        const auto* dm = registry.find(dIt->second->typeId);
        if (!sm || !dm)
            continue;

        uint32_t outCount = 0;
        core::SignalType srcSig = c.signalType;
        for (const auto& p : sm->ports) {
            if (!p.isOutput) continue;
            if (outCount == c.srcPort) srcSig = p.type;
            ++outCount;
        }
        uint32_t inCount = 0;
        core::SignalType dstSig = c.signalType;
        for (const auto& p : dm->ports) {
            if (p.isOutput) continue;
            if (inCount == c.dstPort) dstSig = p.type;
            ++inCount;
        }

        const auto& srcNode = *sIt->second;
        const auto& dstNode = *dIt->second;
        const bool explicitCvEnvTarget = (dstNode.typeId == "mod.adsr" || dstNode.typeId == "mod.ahd_env"
            || dstNode.typeId == "mod.trig_env" || dstNode.typeId == "mod.ar" || dstNode.typeId == "util.gain");
        if (isClockOrSeqType(srcNode.typeId)
            && (srcSig == core::SignalType::Data || c.signalType == core::SignalType::Data)
            && (dstSig == core::SignalType::CV || explicitCvEnvTarget)) {
            out.push_back({ValidationSeverity::Warning, "MISSED_CLOCK_PULSE", dstNode.id, c.id, 0, dstNode.label,
                           "Clock/Seq Data pulse wired straight into CV envelope/VCA/target without conv.data_to_cv (missed-clock-pulse hazard).", false});
        }
        if (isClockOrSeqType(srcNode.typeId)) {
            if (const auto pwIt = srcNode.params.find("pulseWidth"); pwIt != srcNode.params.end() && pwIt->second < 0.02f) {
                out.push_back({ValidationSeverity::Warning, "MISSED_CLOCK_PULSE", srcNode.id, c.id, 0, srcNode.label,
                               "Ultra-narrow clock pulseWidth (< 0.02) risks skipped downstream CV gate detection.", false});
            }
        }
        if (c.srcPort >= outCount || c.dstPort >= inCount) {
            out.push_back({ValidationSeverity::Error, "INVALID_PORT_INDEX", c.dstNodeId, c.id, 0, dstNode.label,
                           "Cable references out-of-bounds port index.", false});
        } else if (srcSig != dstSig && !core::isDataLikeSignal(srcSig) && !core::isDataLikeSignal(dstSig)) {
            out.push_back({ValidationSeverity::Warning, "SIGNAL_MISMATCH", c.dstNodeId, c.id, 0, dstNode.label,
                           "Cable signal mismatch between " + srcNode.typeId + " and " + dstNode.typeId + ".", false});
        }
    }

    // Orphaned 3D object check (missing view/world OR indirect multi-hop unreachability from view/world)
    if (!scene3DNodes.empty()) {
        if (view3dIds.empty()) {
            for (const auto* s3d : scene3DNodes) {
                if (s3d->typeId != "scene3d.listener") {
                    out.push_back({ValidationSeverity::Warning, "ORPHAN_3D_OBJECT", s3d->id, 0, 0, s3d->label,
                                   "Scene3D node '" + s3d->label + "' has no scene3d.view or scene3d.world in graph.", false});
                }
            }
        } else {
            std::unordered_map<uint64_t, std::vector<uint64_t>> reverseAdj;
            for (const auto& c : doc.cables())
                reverseAdj[c.dstNodeId].push_back(c.srcNodeId);
            std::unordered_set<uint64_t> reachable;
            std::vector<uint64_t> queue = view3dIds;
            for (uint64_t vid : view3dIds)
                reachable.insert(vid);
            for (size_t qi = 0; qi < queue.size(); ++qi) {
                if (const auto it = reverseAdj.find(queue[qi]); it != reverseAdj.end()) {
                    for (uint64_t src : it->second) {
                        if (reachable.insert(src).second)
                            queue.push_back(src);
                    }
                }
            }
            for (const auto* s3d : scene3DNodes) {
                if (s3d->typeId != "scene3d.listener" && !reachable.contains(s3d->id)) {
                    out.push_back({ValidationSeverity::Warning, "ORPHAN_3D_OBJECT", s3d->id, 0, 0, s3d->label,
                                   "Scene3D node '" + s3d->label + "' is not reachable by scene3d.view/world.", false});
                }
            }
        }
    }

    (void) audioOutNodes;
}

} // namespace

std::string PatchValidator::resolveBestTypeId(std::string_view candidate, const nodes::NodeRegistry& registry)
{
    if (registry.find(candidate))
        return std::string(candidate);

    static const std::unordered_map<std::string, std::string> kAliases = {
        {"dist.waveshaper", "fx.waveshaper_curve"},
        {"dist.tape_saturation", "fx.tape_sat"},
        {"dist.tanh", "fx.clipper_soft"},
        {"dist.soft_clip", "fx.clipper_soft"},
        {"flt.lpg", "flt.lpg_vactrol"},
        {"flt.crossover", "flt.biquad"},
        {"flt.dirty", "flt.dirty_drive"},
        {"flt.diode_ladder303", "flt.diode_ladder"},
        {"flt.tuned_comb", "flt.tuned_comb_res"},
        {"analysis.cv_scope", "ana.cv_scope"},
        {"analysis.pitch_detect", "ana.pitch_detect"},
        {"analysis.print", "ana.print_console"},
        {"analysis.phase_scope", "ana.phase_scope"},
        {"fx.stretch", "fx.paul_stretch"},
        {"fx.unison_voices", "fx.comb_chorus"},
        {"fx.vibrato", "fx.phaser_allpass"},
        {"fx.wow_flutter", "fx.tape_damage"},
        {"mod.ahd", "mod.ahd_env"},
        {"mod.lfo_wide", "mod.lfo_wide"},
        {"util.lfo", "mod.lfo"},
        {"osc.basic", "osc.basic"},
        {"util.null_audio_out", "core.audio_out"},
        {"util.null_audio", "core.audio_out"},
        {"util.audio_out", "core.audio_out"},
        {"core.audio_output", "core.audio_out"},
        {"poly.out", "poly.audio_out"}
    };
    const std::string lc = lowerStr(candidate);
    if (const auto it = kAliases.find(lc); it != kAliases.end() && registry.find(it->second))
        return it->second;

    // Prefix / substring token match across all registered 599 nodes
    for (const auto* meta : registry.allMetadata()) {
        if (lowerStr(meta->typeId) == lc)
            return meta->typeId;
    }
    const size_t dot = lc.find('.');
    const std::string suffix = (dot != std::string::npos) ? lc.substr(dot + 1) : lc;
    for (const auto* meta : registry.allMetadata()) {
        const std::string mt = lowerStr(meta->typeId);
        if (!suffix.empty() && mt.find(suffix) != std::string::npos)
            return meta->typeId;
    }
    return {};
}

PatchValidationReport PatchValidator::inspectOnly(
    const PatchDocument& doc,
    const nodes::NodeRegistry& registry)
{
    PatchValidationReport rep;
    validateDocTree(doc, registry, rep.diagnostics);

    // Root-level audio output check
    bool hasOut = false;
    bool hasInCableToOut = false;
    uint64_t outId = 0;
    for (const auto& n : doc.nodes()) {
        if (n.typeId == "core.audio_out") {
            hasOut = true;
            outId = n.id;
            break;
        }
    }
    if (hasOut) {
        for (const auto& c : doc.cables()) {
            if (c.dstNodeId == outId && c.signalType == core::SignalType::Audio)
                hasInCableToOut = true;
        }
    }
    if (!doc.nodes().empty() && (!hasOut || !hasInCableToOut)) {
        rep.diagnostics.push_back({ValidationSeverity::Warning, "DISCONNECTED_AUDIO_OUT", outId, 0, 0, "Audio Out",
                                   hasOut ? "Master Audio Out has no incoming Audio cable." : "Root graph has no core.audio_out node.", false});
    }

    if (!doc.scene().customFragmentShader.empty())
        validateGlslSource(doc.scene().customFragmentShader, 0, "Scene Custom Fragment Shader", rep.diagnostics);

    detail::runDeepValidationRules(doc, registry, rep.diagnostics);

    for (const auto& d : rep.diagnostics) {
        if (d.severity == ValidationSeverity::Error) ++rep.errorCount;
        else if (d.severity == ValidationSeverity::Warning) ++rep.warningCount;
    }
    rep.valid = (rep.errorCount == 0);
    return rep;
}

} // namespace plugit::model
