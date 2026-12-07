#include "plugit/model/GraphDoctor6B.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace plugit::model {
namespace {

struct BusClassifyInfo {
    bool isBus = false;
    bool isSender = false;
    bool isLocal = false;
    core::SignalType sigType = core::SignalType::Audio;
};

BusClassifyInfo classifyBusNode(const std::string& typeId)
{
    auto matchSuffix = [](const std::string& s, core::SignalType& outSig) -> bool {
        if (s == "audio") { outSig = core::SignalType::Audio; return true; }
        if (s == "cv") { outSig = core::SignalType::CV; return true; }
        if (s == "midi") { outSig = core::SignalType::Midi; return true; }
        if (s == "data") { outSig = core::SignalType::Data; return true; }
        if (s == "scene_object") { outSig = core::SignalType::SceneObject; return true; }
        if (s == "scene_material") { outSig = core::SignalType::SceneMaterial; return true; }
        if (s == "scene_surface") { outSig = core::SignalType::SceneSurface; return true; }
        return false;
    };

    BusClassifyInfo info;
    if (typeId.rfind("bus.send_", 0) == 0 && matchSuffix(typeId.substr(9), info.sigType)) {
        info.isBus = true;
        info.isSender = true;
        info.isLocal = false;
    } else if (typeId.rfind("bus.recv_", 0) == 0 && matchSuffix(typeId.substr(9), info.sigType)) {
        info.isBus = true;
        info.isSender = false;
        info.isLocal = false;
    } else if (typeId.rfind("sub.send_", 0) == 0 && matchSuffix(typeId.substr(9), info.sigType)) {
        info.isBus = true;
        info.isSender = true;
        info.isLocal = true;
    } else if (typeId.rfind("sub.recv_", 0) == 0 && matchSuffix(typeId.substr(9), info.sigType)) {
        info.isBus = true;
        info.isSender = false;
        info.isLocal = true;
    }
    return info;
}

const char* sigName(core::SignalType t) noexcept
{
    switch (t) {
        case core::SignalType::Audio: return "Audio";
        case core::SignalType::CV: return "CV";
        case core::SignalType::Midi: return "MIDI";
        case core::SignalType::Data: return "Data";
        case core::SignalType::SceneObject: return "SceneObject";
        case core::SignalType::SceneMaterial: return "SceneMaterial";
        case core::SignalType::SceneSurface: return "SceneSurface";
    }
    return "Signal";
}

uint32_t countDfsFeedbackEdges(const PatchDocument& doc)
{
    std::unordered_map<uint64_t, std::vector<uint64_t>> adj;
    for (const auto& n : doc.nodes())
        adj[n.id] = {};
    for (const auto& c : doc.cables())
        adj[c.srcNodeId].push_back(c.dstNodeId);

    std::unordered_map<uint64_t, uint8_t> color; // 0=unvisited, 1=visiting, 2=done
    uint32_t backEdges = 0;

    auto dfs = [&](auto& self, uint64_t u) -> void {
        color[u] = 1;
        for (uint64_t v : adj[u]) {
            const uint8_t c = color[v];
            if (c == 1) {
                ++backEdges;
            } else if (c == 0) {
                self(self, v);
            }
        }
        color[u] = 2;
    };

    for (const auto& n : doc.nodes()) {
        if (color[n.id] == 0)
            dfs(dfs, n.id);
    }
    return backEdges;
}

} // namespace

std::string GraphDoctorReport::formatTextReport() const
{
    std::ostringstream os;
    os << "Plugit Graph Doctor Report\n";
    os << "  Health: " << (healthy ? "HEALTHY" : "ISSUES FOUND")
       << " | Nodes: " << nodeCount << " | Cables: " << cableCount
       << " | Errors: " << errorCount << " | Warnings: " << warningCount
       << " | Info: " << infoCount << " | Fixable: " << fixableCount << "\n";
    os << "  Compute: estVoices=" << estimatedTotalVoices
       << " | maxOversample=" << maxOversampleFactor << "x"
       << " | cpuWeight=" << estimatedCpuWeight
       << " | feedbackCycles=" << feedbackCycleCount << "\n";
    for (const auto& b : busPairings) {
        os << "  Bus [" << (b.isLocalSubBus ? "sub" : "bus") << ":" << sigName(b.signalType)
           << " ch=" << b.channel << "] send=" << b.senderCount << " recv=" << b.receiverCount << "\n";
    }
    for (const auto& iss : issues) {
        const char* sev = (iss.severity == GraphDoctorIssue::Severity::Error) ? "ERROR"
                        : (iss.severity == GraphDoctorIssue::Severity::Warning ? "WARN" : "INFO");
        os << "  [" << sev << "] (" << iss.code << ") " << iss.title;
        if (iss.nodeId != 0) os << " [node #" << iss.nodeId << "]";
        if (iss.fixable) os << " [auto-fixable]";
        os << " — " << iss.detail << "\n";
    }
    return os.str();
}

GraphDoctorReport GraphDoctor6B::analyze(
    const PatchDocument& doc,
    const nodes::NodeRegistry& registry)
{
    GraphDoctorReport rep;
    rep.nodeCount = doc.nodes().size();
    rep.cableCount = doc.cables().size();

    bool hasAudioOut = false;
    bool hasHostOutBridge = false;
    std::unordered_map<uint64_t, size_t> inCount, outCount;
    for (const auto& c : doc.cables()) {
        ++outCount[c.srcNodeId];
        ++inCount[c.dstNodeId];
    }

    // Check duplicate cables
    std::unordered_map<std::string, uint64_t> seenCables;
    for (const auto& c : doc.cables()) {
        const std::string key = std::to_string(c.srcNodeId) + ":" + std::to_string(c.srcPort)
                              + "->" + std::to_string(c.dstNodeId) + ":" + std::to_string(c.dstPort);
        if (seenCables.count(key) > 0) {
            rep.issues.push_back({
                GraphDoctorIssue::Severity::Warning, "DUPLICATE_CABLE", c.srcNodeId, c.id,
                "Duplicate signal cable",
                "Two identical cables connect node #" + std::to_string(c.srcNodeId) + " port " + std::to_string(c.srcPort)
                    + " to node #" + std::to_string(c.dstNodeId) + " port " + std::to_string(c.dstPort) + ".",
                true
            });
        } else {
            seenCables[key] = c.id;
        }
    }

    // Track global & local wireless BusBank pairings: (isLocal, sigType, channel) -> (sends, recvs, firstNode)
    struct BusAgg { int sends = 0; int recvs = 0; uint64_t sampleNodeId = 0; };
    std::map<std::tuple<bool, int, int>, BusAgg> busMap;

    for (const auto& n : doc.nodes()) {
        if (n.typeId == "core.audio_out")
            hasAudioOut = true;
        if (n.typeId == "bus.send_audio" || n.typeId == "ui.jack_out"
            || (n.typeId == "core.midi_out" && doc.exportConfig().isMidiEffect))
            hasHostOutBridge = true;

        const auto* meta = registry.find(n.typeId);
        if (meta == nullptr) {
            rep.issues.push_back({
                GraphDoctorIssue::Severity::Error, "UNKNOWN_NODE_TYPE", n.id, 0,
                "Unregistered node type",
                "Node type '" + n.typeId + "' was not found in active NodeRegistry.",
                false
            });
            continue;
        }

        // Parameter range checks
        for (const auto& pd : meta->parameters) {
            const auto pit = n.params.find(pd.id);
            if (pit != n.params.end()) {
                if (!std::isfinite(pit->second) || pit->second < pd.minValue - 1.0e-4f || pit->second > pd.maxValue + 1.0e-4f) {
                    rep.issues.push_back({
                        GraphDoctorIssue::Severity::Warning, "PARAM_OUT_OF_RANGE", n.id, 0,
                        "Parameter out of declared bounds",
                        n.typeId + " parameter '" + std::string(pd.id) + "' is out of ["
                            + std::to_string(pd.minValue) + ", " + std::to_string(pd.maxValue) + "].",
                        true
                    });
                }
            }
        }

        // Estimate polyphonic / parallel CPU cost & oversampling warnings
        int voicesOrCopies = 1;
        int osPow = 0;
        if (n.typeId == "mod.poly_module" || n.typeId == "core.poly_container") {
            const auto vit = n.params.find("voices");
            voicesOrCopies = (vit != n.params.end()) ? std::clamp(static_cast<int>(std::lround(vit->second)), 1, 32) : 16;
            const auto oit = n.params.find("oversample");
            osPow = (oit != n.params.end()) ? std::clamp(static_cast<int>(std::lround(oit->second)), 0, 2) : 0;
        } else if (n.typeId == "mod.parallel_module") {
            const auto cit = n.params.find("copies");
            voicesOrCopies = (cit != n.params.end()) ? std::clamp(static_cast<int>(std::lround(cit->second)), 1, 32) : 4;
            const auto oit = n.params.find("oversample");
            osPow = (oit != n.params.end()) ? std::clamp(static_cast<int>(std::lround(oit->second)), 0, 2) : 0;
        } else if (n.typeId == "mod.subgraph" || n.typeId == "mod.module") {
            const auto oit = n.params.find("oversample");
            osPow = (oit != n.params.end()) ? std::clamp(static_cast<int>(std::lround(oit->second)), 0, 2) : 0;
        }
        const int osFactor = (osPow == 2) ? 4 : ((osPow == 1) ? 2 : 1);
        rep.maxOversampleFactor = std::max(rep.maxOversampleFactor, osFactor);
        rep.estimatedTotalVoices += voicesOrCopies;
        rep.estimatedCpuWeight += static_cast<double>(voicesOrCopies * osFactor);

        if (voicesOrCopies >= 16 && osFactor >= 4) {
            rep.issues.push_back({
                GraphDoctorIssue::Severity::Warning, "HIGH_CONTAINER_CPU", n.id, 0,
                "High oversampling x voice budget",
                n.typeId + " configured for " + std::to_string(voicesOrCopies) + "x instances @ "
                    + std::to_string(osFactor) + "x oversampling (" + std::to_string(voicesOrCopies * osFactor) + "x inner ops).",
                false
            });
        }

        // Check wireless bus pairing
        const auto bi = classifyBusNode(n.typeId);
        if (bi.isBus) {
            const auto chIt = n.params.find("channel");
            const int ch = (chIt != n.params.end()) ? std::clamp(static_cast<int>(std::lround(chIt->second)), 0, 31) : 0;
            auto& agg = busMap[{bi.isLocal, static_cast<int>(bi.sigType), ch}];
            if (bi.isSender) ++agg.sends;
            else ++agg.recvs;
            if (agg.sampleNodeId == 0) agg.sampleNodeId = n.id;
        }

        // Check isolated output-producing nodes
        const bool hasOutputs = std::any_of(meta->ports.begin(), meta->ports.end(),
                                            [](const core::PortDescriptor& p) { return p.isOutput; });
        const bool isSinkExempt = bi.isSender || n.typeId == "core.audio_out" || n.typeId == "core.midi_out"
                               || n.typeId.rfind("ana.", 0) == 0 || n.typeId == "mod.rack_canvas";
        if (hasOutputs && !isSinkExempt && outCount[n.id] == 0 && inCount[n.id] == 0 && doc.nodes().size() > 1) {
            rep.issues.push_back({
                GraphDoctorIssue::Severity::Info, "FLOATING_NODE", n.id, 0,
                "Unconnected node on canvas",
                "Node '" + (n.label.empty() ? n.typeId : n.label) + "' has no connected input or output cables.",
                false
            });
        }
    }

    for (const auto& [key, agg] : busMap) {
        const auto [isLocal, sigInt, ch] = key;
        const auto sig = static_cast<core::SignalType>(sigInt);
        rep.busPairings.push_back({isLocal, sig, ch, agg.sends, agg.recvs});
        if (agg.recvs > 0 && agg.sends == 0) {
            rep.issues.push_back({
                GraphDoctorIssue::Severity::Warning, "UNMATCHED_BUS_RECV", agg.sampleNodeId, 0,
                "Wireless Bus receiver has no sender",
                std::string(isLocal ? "Local sub." : "Global bus.") + "recv (" + sigName(sig) + " ch "
                    + std::to_string(ch) + ") has " + std::to_string(agg.recvs) + " receiver(s) but 0 active senders.",
                false
            });
        } else if (agg.sends > 0 && agg.recvs == 0) {
            rep.issues.push_back({
                GraphDoctorIssue::Severity::Info, "UNUSED_BUS_SEND", agg.sampleNodeId, 0,
                "Wireless Bus sender has no receiver",
                std::string(isLocal ? "Local sub." : "Global bus.") + "send (" + sigName(sig) + " ch "
                    + std::to_string(ch) + ") has " + std::to_string(agg.sends) + " sender(s) and 0 receivers in this graph.",
                false
            });
        }
    }

    if (!doc.nodes().empty() && !hasAudioOut && !hasHostOutBridge) {
        rep.issues.push_back({
            GraphDoctorIssue::Severity::Error, "MISSING_AUDIO_OUT", 0, 0,
            "No Master Audio Out node",
            "Graph contains active nodes but lacks core.audio_out; audio will be silent in standalone/plugin hosts.",
            true
        });
    }

    rep.feedbackCycleCount = countDfsFeedbackEdges(doc);
    if (rep.feedbackCycleCount > 0) {
        rep.issues.push_back({
            GraphDoctorIssue::Severity::Info, "FEEDBACK_DELAY_BREAK", 0, 0,
            "Directed feedback cycle breaks at 64 samples",
            "Detected " + std::to_string(rep.feedbackCycleCount) + " feedback back-edge(s); GraphCompiler inserts a 1-sub-block delay automatically.",
            false
        });
    }

    for (const auto& iss : rep.issues) {
        if (iss.severity == GraphDoctorIssue::Severity::Error) ++rep.errorCount;
        else if (iss.severity == GraphDoctorIssue::Severity::Warning) ++rep.warningCount;
        else ++rep.infoCount;
        if (iss.fixable) ++rep.fixableCount;
    }
    rep.healthy = (rep.errorCount == 0 && rep.warningCount == 0);
    return rep;
}

GraphAutoFixResult GraphDoctor6B::applyAutoFixes(
    PatchDocument& doc,
    const nodes::NodeRegistry& registry,
    bool recordUndo)
{
    GraphAutoFixResult res;

    // 1. Deduplicate identical cables
    std::unordered_set<std::string> seen;
    std::vector<uint64_t> dupIds;
    for (const auto& c : doc.cables()) {
        const std::string key = std::to_string(c.srcNodeId) + ":" + std::to_string(c.srcPort)
                              + "->" + std::to_string(c.dstNodeId) + ":" + std::to_string(c.dstPort);
        if (!seen.insert(key).second)
            dupIds.push_back(c.id);
    }
    for (size_t i = 0; i < dupIds.size(); ++i) {
        if (doc.removeCable(dupIds[i], recordUndo && i == 0)) {
            ++res.duplicateCablesRemoved;
            res.modified = true;
        }
    }

    // 2. Clamp out-of-range node parameters to metadata [minValue, maxValue]
    std::vector<std::tuple<uint64_t, std::string, float>> clamps;
    for (const auto& n : doc.nodes()) {
        const auto* meta = registry.find(n.typeId);
        if (!meta) continue;
        for (const auto& pd : meta->parameters) {
            const auto pit = n.params.find(pd.id);
            if (pit != n.params.end()) {
                const float val = pit->second;
                if (!std::isfinite(val)) {
                    clamps.emplace_back(n.id, std::string(pd.id), pd.defaultValue);
                } else if (val < pd.minValue - 1.0e-4f || val > pd.maxValue + 1.0e-4f) {
                    clamps.emplace_back(n.id, std::string(pd.id), std::clamp(val, pd.minValue, pd.maxValue));
                }
            }
        }
    }
    for (size_t i = 0; i < clamps.size(); ++i) {
        const auto& [nid, pname, target] = clamps[i];
        if (doc.setNodeParam(nid, pname, target, recordUndo && i == 0 && !res.modified)) {
            ++res.paramsClamped;
            res.modified = true;
        }
    }

    // 3. Add core.audio_out if missing when audio-producing nodes exist
    bool hasOut = false;
    uint64_t candidateAudioSrc = 0;
    uint32_t candidatePort = 0;
    float maxX = 120.0f;
    float avgY = 160.0f;
    for (const auto& n : doc.nodes()) {
        maxX = std::max(maxX, n.x);
        avgY = 0.5f * (avgY + n.y);
        if (n.typeId == "core.audio_out") {
            hasOut = true;
            break;
        }
        if (const auto* meta = registry.find(n.typeId)) {
            for (uint32_t p = 0; p < static_cast<uint32_t>(meta->ports.size()); ++p) {
                if (meta->ports[p].isOutput && meta->ports[p].type == core::SignalType::Audio) {
                    candidateAudioSrc = n.id;
                    candidatePort = p;
                }
            }
        }
    }
    if (!doc.nodes().empty() && !hasOut) {
        const uint64_t outId = doc.addNode(registry, "core.audio_out", maxX + 220.0f, avgY, recordUndo && !res.modified);
        if (outId != 0) {
            if (candidateAudioSrc != 0) {
                doc.addCable(core::SignalType::Audio, candidateAudioSrc, candidatePort, outId, 0, false);
                doc.addCable(core::SignalType::Audio, candidateAudioSrc, candidatePort, outId, 1, false);
            }
            ++res.audioOutWired;
            res.modified = true;
        }
    }

    return res;
}

} // namespace plugit::model
